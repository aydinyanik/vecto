#include "skia_lens_flare_spots.hpp"
#include "lens_flare_spots_shader.hpp"
#include "skia_lens_flare_occlusion.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/application/lens_flare_spot_reports.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/half_float.hpp"
#include "include/core/SkBlendMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

// Bright Spots detection (LF-4b), entirely on the GPU and bounded: the input is pooled
// once into an analysis image of 16 to 32 texels per cell (lens_flare_spot_grid), then
// a chain of passes over at most kLensFlareSpotMaxCells texels finds each cell's spot
// and the soft selection (Threshold, Min Spacing, Max Lights) that the flare reads. The
// rules live in lens_flare_spots_shader.cpp.
namespace vecto::renderer::detail {
namespace {
const SkSamplingOptions kNearest(SkFilterMode::kNearest);
const SkSamplingOptions kLinear(SkFilterMode::kLinear);

// One small data surface: untagged F16, read back raw (no colour conversion).
struct Pass final {
  SkSurface& surface;
  SceneDrawMetrics& metrics;

  sk_sp<SkImage> run(SkRuntimeShaderBuilder& builder, int width, int height) {
    auto target = surface.makeSurface(working_info(width, height));
    if (!target) {
      ++metrics.effect_surface_failures;
      return {};
    }
    ++metrics.effect_surface_allocations;
    SkPaint paint;
    paint.setShader(builder.makeShader());
    paint.setBlendMode(SkBlendMode::kSrc);
    target->getCanvas()->drawPaint(paint);
    ++metrics.draw_calls;
    return target->makeImageSnapshot();
  }
};

sk_sp<SkShader> raw(const sk_sp<SkImage>& image, const SkSamplingOptions& sampling = kNearest) {
  return image ? image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, sampling) : nullptr;
}

// The report's context: what the callback needs to turn texels into spots.
struct Report final {
  core::Uuid effect;
  std::uint64_t key{};
  core::LensFlareSpotGrid grid;
  core::Point offset{};
};

void complete_report(void* opaque, std::unique_ptr<const SkImage::AsyncReadResult> pixels) {
  std::unique_ptr<Report> read(static_cast<Report*>(opaque));
  if (!pixels || pixels->count() != 1) return;
  const auto* mapped = static_cast<const char*>(pixels->data(0));
  application::LensFlareSpotReport report;
  report.effect = read->effect;
  report.key = read->key;
  const auto& grid = read->grid;
  report.candidates = std::size_t(grid.columns) * std::size_t(grid.rows);
  for (std::size_t i = 0; i < report.candidates; ++i) {
    std::array<std::uint16_t, 4> texel{};
    std::memcpy(texel.data(), mapped + i * sizeof(texel), sizeof(texel));
    const auto code = std::lround(core::half_to_float(texel[2]));
    if (code < 1 || code > 3) continue;
    const auto column = std::int32_t(i % std::size_t(grid.columns));
    const auto row = std::int32_t(i / std::size_t(grid.columns));
    const auto center = core::lens_flare_spot_cell_center(grid, column, row);
    application::LensFlareSpot spot;
    spot.position = {center.x + core::half_to_float(texel[0]) + read->offset.x,
                     center.y + core::half_to_float(texel[1]) + read->offset.y};
    spot.weight = std::clamp(core::half_to_float(texel[3]), 0.f, 1.f);
    spot.state = code == 1 ? application::LensFlareSpotState::spaced
        : code == 2 ? application::LensFlareSpotState::over_max : application::LensFlareSpotState::active;
    // A spot near a cell edge is shared by the cells around it (their weights sum to
    // one): the report lists it once, at its weighted position.
    const auto same = std::ranges::find_if(report.spots, [&](const application::LensFlareSpot& kept) {
      return std::hypot(kept.position.x - spot.position.x, kept.position.y - spot.position.y) < 1.5 * grid.texel;
    });
    if (same == report.spots.end()) {
      report.spots.push_back(spot);
      continue;
    }
    const float total = same->weight + spot.weight;
    if (total > 1e-6f) {
      same->position = {(same->position.x * same->weight + spot.position.x * spot.weight) / total,
                        (same->position.y * same->weight + spot.position.y * spot.weight) / total};
    }
    same->weight = std::min(total, 1.f);
    same->state = std::max(same->state, spot.state);
  }
  // A light fading in or out below 5 % is not reported as one.
  std::erase_if(report.spots, [](const application::LensFlareSpot& spot) {
    return spot.state == application::LensFlareSpotState::active && spot.weight < .05f;
  });
  application::LensFlareSpotReports::instance().publish(std::move(report));
}

// The Mask-object coverage over the whole frame and the Field occluders' map, then
// each light's visibility over its own disc at the position the GPU found.
sk_sp<SkShader> spot_visibility(SkSurface& surface, const core::EvaluatedEffect& effect,
                                const core::EvaluatedLensFlare& flare, const sk_sp<SkImage>& state,
                                SceneDrawMetrics& metrics) {
  const auto& spots = *flare.spots;
  const bool masks = !effect.lens_flare_occluder_scenes.empty();
  const bool fields = !spots.fields.empty();
  if ((!masks && !fields) || flare.lights.empty() || !core::lens_flare_reacts_to_occlusion(flare)) return {};
  const auto& frame = spots.grid.frame;
  const double radius = flare.lights.front().occlusion.radius;
  sk_sp<SkShader> coverage;
  SkV4 map{};
  if (masks) {
    const double span = std::max({frame.width, frame.height, 1e-6});
    const double texels_per_unit = std::min(1024. / span, std::max(4. / std::max(radius, 1e-6), 256. / span));
    coverage = lens_flare_occluder_coverage(surface, effect, frame, texels_per_unit, metrics);
    if (!coverage) return {};
    map = {float(frame.x), float(frame.y), float(texels_per_unit), 0};
  }
  sk_sp<SkShader> field_map;
  if (fields) {
    const auto info = SkImageInfo::Make(spots.field_columns, spots.field_rows, kGray_8_SkColorType, kOpaque_SkAlphaType);
    std::vector<std::uint8_t> bytes(spots.fields.size());
    for (std::size_t i = 0; i < bytes.size(); ++i)
      bytes[i] = std::uint8_t(std::lround(std::clamp(spots.fields[i], 0.f, 1.f) * 255.f));
    const auto image = SkImages::RasterFromData(info, SkData::MakeWithCopy(bytes.data(), bytes.size()),
                                                std::size_t(spots.field_columns));
    field_map = raw(image, kLinear);
    if (!field_map) return {};
  }
  std::array<SkV4, 16> points{};
  for (std::size_t j = 0; j < points.size(); ++j) {
    const auto first = core::lens_flare_occlusion_sample(2 * j);
    const auto second = core::lens_flare_occlusion_sample(2 * j + 1);
    points[j] = {float(first.x), float(first.y), float(second.x), float(second.y)};
  }
  const auto& grid = spots.grid;
  SkRuntimeShaderBuilder builder(sk_ref_sp(&lens_flare_spot_effect(LensFlareSpotPass::visibility)));
  const auto transparent = SkShaders::Color(SK_ColorTRANSPARENT);
  builder.child("state") = raw(state);
  builder.child("coverage") = coverage ? coverage : transparent;
  builder.child("fieldMap") = field_map ? field_map : transparent;
  builder.uniform("useCoverage") = coverage ? 1 : 0;
  builder.uniform("useFields") = field_map ? 1 : 0;
  builder.uniform("coverageMap") = map;
  builder.uniform("fieldFrame") = SkV4{float(frame.x), float(frame.y),
      float(std::max(spots.field_columns - 1, 1) / std::max(frame.width, 1e-6)),
      float(std::max(spots.field_rows - 1, 1) / std::max(frame.height, 1e-6))};
  builder.uniform("grid") = SkV4{float(grid.columns), float(grid.cell), float(frame.x), float(frame.y)};
  builder.uniform("extra") = SkV4{float(frame.width), float(frame.height), float(radius), 0};
  builder.uniform("shiftBy") = SkV2{float(effect.lens_flare.offset_x), float(effect.lens_flare.offset_y)};
  builder.uniform("points").set(points.data(), int(points.size()));
  Pass pass{surface, metrics};
  const auto lights = int(flare.lights.size());
  const auto image = pass.run(builder, lights, 1);
  return image ? image->makeShader(kNearest) : nullptr;
}
} // namespace

bool detect_lens_flare_spots(SkSurface& surface, const core::EvaluatedEffect& effect, const core::EvaluatedLensFlare& flare,
    const SkMatrix& to_pixels, const sk_sp<SkImage>& input, LensFlareSpotShaders& shaders, SceneDrawMetrics& metrics) {
  if (!flare.spots || !input || flare.lights.empty()) return false;
  const auto& settings = effect.lens_flare;
  const auto& grid = flare.spots->grid;
  const int cells = grid.columns * grid.rows;
  if (cells <= 0 || std::size_t(cells) != flare.lights.size() || grid.texels_x <= 0 || grid.texels_y <= 0) return false;
  Pass pass{surface, metrics};
  const double stability = std::clamp(settings.spot_stability, 0., 1.);
  const double side = grid.cell / grid.texel;
  // Soft edges: a narrow knee at Stability 0, a wide cross-fade at 100 %.
  const double soft = .02 + .3 * stability;

  // 1. The analysis image: (max luminance, mean luminance, luminance centroid) and the
  // mean colour of each texel's footprint in the input.
  std::array<sk_sp<SkImage>, 2> pool;
  for (int mode = 0; mode < 2; ++mode) {
    SkRuntimeShaderBuilder builder(sk_ref_sp(&lens_flare_spot_effect(LensFlareSpotPass::pool)));
    builder.child("source") = input->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, kNearest);
    builder.uniform("toX") = SkV3{to_pixels.getScaleX(), to_pixels.getSkewX(), to_pixels.getTranslateX()};
    builder.uniform("toY") = SkV3{to_pixels.getSkewY(), to_pixels.getScaleY(), to_pixels.getTranslateY()};
    builder.uniform("grid") = SkV4{float(grid.frame.x), float(grid.frame.y), float(grid.texel), float(mode)};
    builder.uniform("stage") = SkV2{float(input->width()), float(input->height())};
    pool[std::size_t(mode)] = pass.run(builder, grid.texels_x,
                                       grid.texels_y);
    if (!pool[std::size_t(mode)]) return false;
  }

  // 2. Each cell's spot: (offset, score, weight) and (size, peak, share).
  const SkV4 cell_info{float(side), float(.5 * stability * side), float(grid.columns), float(grid.rows)};
  const SkV4 extent{float(grid.texels_x), float(grid.texels_y), float(grid.frame.width / grid.texel),
                    float(grid.frame.height / grid.texel)};
  const double threshold = std::max(settings.spot_threshold, 0.);
  const double knee = std::max(.005, threshold * (.03 + .25 * stability));
  std::array<sk_sp<SkImage>, 2> candidates;
  for (int mode = 0; mode < 2; ++mode) {
    SkRuntimeShaderBuilder builder(sk_ref_sp(&lens_flare_spot_effect(LensFlareSpotPass::cells)));
    builder.child("peaks") = raw(pool[0]);
    builder.child("levels") = raw(pool[0], kLinear);
    builder.uniform("cellInfo") = cell_info;
    builder.uniform("extent") = extent;
    builder.uniform("detect") = SkV4{float(threshold), float(knee), float(grid.texel), float(mode)};
    candidates[std::size_t(mode)] = pass.run(builder, cells, 1);
    if (!candidates[std::size_t(mode)]) return false;
  }

  // 3. Min Spacing: suppressed by every brighter spot nearby, then again by the
  // survivors only, so a chain of close spots keeps every other one.
  const SkV4 spacing{float(grid.frame.width), float(grid.frame.height), float(std::max(settings.spot_spacing, 1.)),
                   float(soft)};
  sk_sp<SkImage> weights;
  for (int refine = 0; refine < 2; ++refine) {
    SkRuntimeShaderBuilder builder(sk_ref_sp(&lens_flare_spot_effect(LensFlareSpotPass::spacing)));
    builder.child("cand") = raw(candidates[0]);
    builder.child("detail") = raw(candidates[1]);
    builder.child("first") = weights ? raw(weights) : SkShaders::Color(SK_ColorTRANSPARENT);
    builder.uniform("grid") = SkV4{float(grid.columns), float(grid.rows), float(grid.cell), float(refine)};
    builder.uniform("spacing") = spacing;
    builder.uniform("texel") = float(grid.texel);
    weights = pass.run(builder, cells, 1);
    if (!weights) return false;
  }

  // 4. Max Lights: each spot's rank by brightness (ties in cell order).
  SkRuntimeShaderBuilder ranking(sk_ref_sp(&lens_flare_spot_effect(LensFlareSpotPass::rank)));
  ranking.child("weights") = raw(weights);
  ranking.child("detail") = raw(candidates[1]);
  ranking.uniform("grid") = SkV2{float(grid.columns), float(grid.rows)};
  const auto ranks = pass.run(ranking, cells, 1);
  if (!ranks) return false;

  // 5. What the flare reads (state, colour) and the report.
  const auto light = working_color(settings.light_color);
  const auto max_lights = float(std::clamp(std::llround(settings.max_lights), 1ll, 1000ll));
  std::array<sk_sp<SkImage>, 3> outputs;
  for (int mode = 0; mode < 3; ++mode) {
    SkRuntimeShaderBuilder builder(sk_ref_sp(&lens_flare_spot_effect(LensFlareSpotPass::final)));
    builder.child("cand") = raw(candidates[0]);
    builder.child("detail") = raw(candidates[1]);
    builder.child("weights") = raw(weights);
    builder.child("ranks") = raw(ranks);
    builder.child("colors") = raw(pool[1], kLinear);
    builder.uniform("grid") = SkV4{float(grid.columns), float(grid.rows), float(grid.cell), float(grid.texel)};
    builder.uniform("frameSize") = SkV4{float(grid.frame.width), float(grid.frame.height), max_lights,
        settings.quality == core::LensFlareQuality::fast ? 1.f : 0.f};
    builder.uniform("look") = SkV4{float(threshold), float(std::clamp(settings.spot_color_from_image, 0., 1.)),
        float(std::clamp(settings.spot_intensity_from_brightness, 0., 1.)),
        float(std::clamp(settings.spot_size_by_area, 0., 1.))};
    builder.uniform("lightColor") = SkV4{light.fR, light.fG, light.fB, float(soft)};
    builder.uniform("reference") = SkV2{float(std::max(settings.source_size, 1.)), float(mode)};
    outputs[std::size_t(mode)] = pass.run(builder, cells, 1);
    if (!outputs[std::size_t(mode)]) return false;
  }
  shaders.state = outputs[0]->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, kNearest);
  shaders.color = outputs[1]->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, kNearest);
  shaders.visibility = spot_visibility(surface, effect, flare, outputs[0], metrics);

  // The report: a compact asynchronous transfer (8 bytes per cell) that only the
  // canvas markers and describe read; the frame never waits for it.
  ++metrics.gpu_readbacks;
  outputs[2]->asyncRescaleAndReadPixels(outputs[2]->imageInfo(), SkIRect::MakeWH(cells, 1), SkImage::RescaleGamma::kSrc,
      SkImage::RescaleMode::kNearest, complete_report,
      new Report{effect.effect, flare.spots->key, grid, {settings.offset_x, settings.offset_y}});
  return true;
}
} // namespace vecto::renderer::detail
