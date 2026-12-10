#include "skia_lens_flare_image_ghost.hpp"
#include "skia_lens_flare_dirt.hpp"
#include "skia_lens_flare_occlusion.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_lens_flare.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkString.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

namespace vecto::renderer::detail {
namespace {
constexpr std::size_t kLevels = 6;
// The aperture's samples: fewer while editing and playing, more for final output. The same
// reflections and shapes draw in both, so the look does not change on export.
constexpr int kTapsLive = 32;
constexpr int kTapsFinal = 64;

// A pixel above Threshold sends light into the lens. Near display white it also stands in for
// the much brighter light that clipped there (Highlight Recovery), so a lamp outweighs a pale
// wall of the same pixel value. Mask-object occluders hide what they cover.
constexpr const char* kHighlights = R"(
  uniform shader image;
  uniform shader cover;
  uniform float low;
  uniform float high;
  uniform float recovery;
  uniform float masked;
  half4 main(float2 p) {
    float3 c = float3(image.eval(p).rgb);
    float peak = max(c.r, max(c.g, c.b));
    float keep = smoothstep(low, high, peak);
    float clipped = clamp((peak - high) / max(1.0 - high, 0.02), 0.0, 1.0);
    float gain = 1.0 + recovery * clipped * clipped;
    float open = 1.0 - masked * float(cover.eval(p).a);
    return half4(half3(c * keep * gain * open), 1.0);
  }
)";

// One reflection. The light at output pixel p comes from every point of the aperture around
// it: the highlight read through each sample lies at (sample's ghost centre - pivot) / m. The
// lens rim clips each of those ghosts by its own distance from the Lens Center, so a lamp near
// the frame's edge forms a lemon or a crescent, whatever else is in the image. Dispersion moves
// each sample's wavelength along the magnification, so edges split into colour with no extra reads.
constexpr const char* kReflection = R"(
  uniform shader bright;
  uniform shader dirt;
  uniform float4 taps[%d];
  uniform float3 tapColor[%d];
  uniform float2 center;
  uniform float2 pivot;
  uniform float4 map;
  uniform float3 optics;
  uniform float3 rim;
  uniform float2 extent;
  uniform float3 tintNear;
  uniform float3 tintFar;
  uniform float2 look;
  uniform int dirtMode;
  half4 main(float2 p) {
    float radius = optics.x;
    float curve = optics.y;
    float invHalf = extent.x;
    float growth = extent.y;
    float3 sum = float3(0.0);
    for (int i = 0; i < %d; ++i) {
      float4 tap = taps[i];
      float2 q = p + tap.xy * radius - center;
      float off = length(q) * invHalf;
      float2 dir = q * invHalf / max(off, 0.0005);
      float2 place = -tap.xy;
      float d = length(place - dir * rim.x * off) / 1.15;
      float open = 1.0 - smoothstep(1.0 - rim.y, 1.0 + 0.1 * rim.y, d);
      float away = clamp(0.5 - 0.5 * dot(place, dir), 0.0, 1.0);
      float side = 1.0 - rim.z * min(off, 1.0) * away;
      // The bend eases off towards the frame's edge, or a large reflection curls straight lines into loops.
      float bend = off * off / (1.0 + off * off);
      float scale = 1.0 + 3.0 * curve * bend + tap.w * optics.z * mix(1.0, 2.0 * off, growth);
      float2 r = q * scale;
      float2 source = pivot + float2(map.x * r.x + map.y * r.y, map.z * r.x + map.w * r.y);
      sum += float3(bright.eval(source).rgb) * tapColor[i] * (tap.z * open * side);
    }
    float grey = dot(sum, float3(0.2126, 0.7152, 0.0722));
    float3 body = mix(float3(grey), sum, look.x);
    float across = clamp(length(p - center) * invHalf, 0.0, 1.0);
    float3 rgb = body * mix(tintNear, tintFar, across);
    if (dirtMode != 0 && look.y > 0.0) {
      half4 m = dirt.eval(p);
      float mask = dirtMode == 1 ? float(m.a) : dot(float3(m.rgb), float3(0.2126, 0.7152, 0.0722));
      rgb *= mix(1.0, 0.25 + 1.5 * mask, look.y);
    }
    return half4(half3(rgb), 0.0);
  }
)";

// A light of the flare added to the highlights: a soft disc, dimmed by what occludes it.
constexpr const char* kLightSpot = R"(
  uniform shader visibility;
  uniform float3 frame;
  uniform float3 color;
  uniform float3 occ;
  half4 main(float2 p) {
    float2 q = (p - frame.xy) / frame.z;
    float fade = exp(-3.0 * dot(q, q));
    float seen = occ.x > 0.5 ? pow(float(visibility.eval(float2(occ.y, 0.5)).r), occ.z) : 1.0;
    return half4(half3(color * fade * seen), 0.0);
  }
)";

// The filled buffer onto the stage: radiance added, and alpha where the plate is transparent.
constexpr const char* kComposite = R"(
  uniform shader ghosts;
  half4 main(float2 p) {
    float3 c = float3(ghosts.eval(p).rgb);
    return half4(half3(c), half(clamp(max(c.r, max(c.g, c.b)), 0.0, 1.0)));
  }
)";

// The scattered light of Veil, tinted.
constexpr const char* kVeil = R"(
  uniform shader near;
  uniform shader wide;
  uniform float3 tint;
  half4 main(float2 p) {
    float3 c = float3(near.eval(p).rgb) * 0.45 + float3(wide.eval(p).rgb) * 1.3;
    return half4(half3(c * tint), 0.0);
  }
)";

SkRuntimeEffect& effect_of(const char* source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!result.effect) throw std::runtime_error(std::string("Lens Flare Image Ghost shader: ") + result.errorText.c_str());
  return *result.effect.release();
}

SkRuntimeEffect& reflection_effect(int taps) {
  const auto make = [](int count) -> SkRuntimeEffect& {
    SkString source;
    source.printf(kReflection, count, count, count);
    return effect_of(source.c_str());
  };
  static SkRuntimeEffect& live = make(kTapsLive);
  static SkRuntimeEffect& final_output = make(kTapsFinal);
  return taps == kTapsFinal ? final_output : live;
}

struct HighlightKey final {
  double threshold, knee, recovery, lights, mask;
  friend bool operator==(const HighlightKey&, const HighlightKey&) = default;
};
struct Highlights final {
  HighlightKey key;
  std::array<sk_sp<SkImage>, kLevels> levels;
};

// The aperture as samples in its unit shape: over a third on the rim, the rest filling it, so a
// lamp's reflection keeps a defined outline and a brighter edge when Edge outweighs Fill.
struct Taps final {
  std::vector<SkV4> shape;
  std::vector<SkV3> color;
};

double polygon_radius(double theta, int blades, double roundness, double rotation) {
  if (blades < 3) return 1.;
  const double sector = 2. * std::numbers::pi / blades;
  const double wrapped = std::fmod(std::fmod(theta - rotation, sector) + sector, sector) - .5 * sector;
  const double polygon = std::cos(.5 * sector) / std::cos(wrapped);
  return polygon + (1. - polygon) * roundness;
}

SkV3 spectrum(double wavelength) {
  // -1 blue .. 1 red, overlapping so a neighbouring pair of samples blends without a step.
  const auto lobe = [](double at, double center) { return std::max(1. - std::abs(at - center) / .95, 0.); };
  return {float(lobe(wavelength, .75)), float(lobe(wavelength, 0.)), float(lobe(wavelength, -.75))};
}

Taps make_taps(const core::LensFlareInstance& ghost, int count) {
  Taps taps;
  taps.shape.resize(std::size_t(count));
  taps.color.resize(std::size_t(count));
  const int rim = count * 3 / 8;
  const int inside = count - rim;
  const double aspect = std::max(ghost.aspect, .05);
  const double edge = std::max(ghost.edge, 0.);
  const double fill = std::max(ghost.fill, 0.);
  const double split = std::clamp(ghost.chroma * 3., 0., 1.);
  double total = 0;
  std::array<double, 3> sums{};
  for (int i = 0; i < count; ++i) {
    const bool on_rim = i < rim;
    const double theta = on_rim ? 2. * std::numbers::pi * (double(i) + .5) / rim : double(i - rim) * 2.39996322972865332;
    const double reach = on_rim ? .96 : std::sqrt((double(i - rim) + .5) / inside) * .88;
    const double outline = polygon_radius(theta, ghost.blades, ghost.shape, ghost.angle) * reach;
    const double weight = on_rim ? edge + .05 : fill + .05;
    // Low-discrepancy, so both the rim and the fill cover every wavelength.
    const double wavelength = 2. * std::fmod(double(i) * .61803398875, 1.) - 1.;
    taps.shape[std::size_t(i)] = {float(std::cos(theta) * outline * aspect), float(std::sin(theta) * outline), float(weight),
                                  float(wavelength)};
    const auto lobes = spectrum(wavelength);
    const SkV3 mixed{float(1. + (lobes.x - 1.) * split), float(1. + (lobes.y - 1.) * split), float(1. + (lobes.z - 1.) * split)};
    taps.color[std::size_t(i)] = mixed;
    total += weight;
    sums[0] += weight * mixed.x;
    sums[1] += weight * mixed.y;
    sums[2] += weight * mixed.z;
  }
  // The same light in total whatever the shape, and white stays white.
  for (int i = 0; i < count; ++i) {
    auto& shape = taps.shape[std::size_t(i)];
    auto& color = taps.color[std::size_t(i)];
    color.x = float(color.x * total / std::max(sums[0], 1e-6));
    color.y = float(color.y * total / std::max(sums[1], 1e-6));
    color.z = float(color.z * total / std::max(sums[2], 1e-6));
    shape.z = float(shape.z / total);
  }
  return taps;
}

// The flare's own lights into the highlights, each dimmed by what occludes it.
void add_flare_lights(SkCanvas& canvas, const core::EvaluatedLensFlare& flare, const LensFlareTexturePass& lights,
                      double amount, const SkMatrix& artboard_to_level, double units_scale, SceneDrawMetrics& metrics) {
  static SkRuntimeEffect& effect = effect_of(kLightSpot);
  const auto transparent = SkShaders::Color(SK_ColorTRANSPARENT);
  const auto one = [&](core::Point position, double radius, const SkColor4f& color, double sample) {
    const auto center = artboard_to_level.mapPoint(SkPoint::Make(float(position.x), float(position.y)));
    const double pixels = std::max(radius * units_scale, 2.);
    SkRuntimeShaderBuilder builder(sk_ref_sp(&effect));
    builder.child("visibility") = lights.visibility ? lights.visibility : transparent;
    builder.uniform("frame") = SkV3{center.x(), center.y(), float(pixels)};
    const float gain = float(amount * 8.);
    builder.uniform("color") = SkV3{color.fR * gain, color.fG * gain, color.fB * gain};
    builder.uniform("occ") = SkV3{lights.use_visibility ? 1.f : 0.f, float(sample), 1.f};
    SkPaint paint;
    paint.setShader(builder.makeShader());
    canvas.drawCircle(center, float(pixels * 1.6), paint);
    ++metrics.draw_calls;
  };
  if (flare.lights.empty()) {
    one(flare.light, std::max(flare.occlusion.radius, 1.), lights.light, .5);
    return;
  }
  for (std::size_t i = 0; i < flare.lights.size(); ++i) {
    const auto color = i < lights.light_colors.size() ? lights.light_colors[i] : SkColor4f{1, 1, 1, 1};
    one(flare.lights[i].position, std::max(flare.lights[i].occlusion.radius, 1.), color, double(i) + .5);
  }
}

// The frame's highlights and their box-filtered levels. The threshold is applied before any
// reduction, or a thin bright line would average away below it.
bool make_highlights(SkSurface& surface, const core::EvaluatedEffect& effect, const core::EvaluatedLensFlare& flare,
                     const LensFlareImageGhostPass& pass, const HighlightKey& key, int work_width, int work_height,
                     Highlights& out, SceneDrawMetrics& metrics) {
  static SkRuntimeEffect& highlight_effect = effect_of(kHighlights);
  const auto transparent = SkShaders::Color(SK_ColorTRANSPARENT);
  const int stage_width = pass.input ? pass.input->width() : work_width;
  const int stage_height = pass.input ? pass.input->height() : work_height;
  const int first_width = std::max(work_width, (stage_width + 1) / 2);
  const int first_height = std::max(work_height, (stage_height + 1) / 2);
  auto first = surface.makeSurface(working_surface_info(first_width, first_height));
  if (!first) {
    ++metrics.effect_surface_failures;
    return false;
  }
  auto* canvas = first->getCanvas();
  canvas->clear(SkColors::kBlack);
  const SkMatrix stage_to_first = SkMatrix::Scale(float(first_width) / float(stage_width), float(first_height) / float(stage_height));
  SkMatrix artboard_to_first = stage_to_first;
  artboard_to_first.preConcat(pass.to_pixels);

  if (pass.input) {
    sk_sp<SkShader> cover = transparent;
    float masked = 0;
    if (key.mask > 0 && !effect.lens_flare_occluder_scenes.empty()) {
      const double span = std::max({flare.frame.width, flare.frame.height, 1e-6});
      const double texels_per_unit = 1024. / span;
      auto coverage = lens_flare_occluder_coverage(surface, effect, flare.frame, texels_per_unit, metrics);
      SkMatrix first_to_artboard;
      if (coverage && artboard_to_first.invert(&first_to_artboard)) {
        SkMatrix first_to_texels = SkMatrix::Scale(float(texels_per_unit), float(texels_per_unit));
        first_to_texels.preTranslate(float(-flare.frame.x), float(-flare.frame.y));
        first_to_texels.preConcat(first_to_artboard);
        SkMatrix local;
        if (first_to_texels.invert(&local)) {
          cover = coverage->makeWithLocalMatrix(local);
          masked = float(key.mask);
        }
      }
    }
    const SkMatrix input_local = SkMatrix::Scale(float(first_width) / float(stage_width), float(first_height) / float(stage_height));
    SkRuntimeShaderBuilder builder(sk_ref_sp(&highlight_effect));
    builder.child("image") = pass.input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear), &input_local);
    builder.child("cover") = cover;
    builder.uniform("low") = float(key.threshold * (1. - key.knee));
    builder.uniform("high") = float(std::max(key.threshold * (1. + .5 * key.knee), key.threshold * (1. - key.knee) + 1e-3));
    builder.uniform("recovery") = float(key.recovery);
    builder.uniform("masked") = masked;
    SkPaint paint;
    paint.setShader(builder.makeShader());
    paint.setBlendMode(SkBlendMode::kSrc);
    canvas->drawRect(SkRect::MakeIWH(first_width, first_height), paint);
    ++metrics.draw_calls;
  }
  if (key.lights > 0) {
    const double units = std::sqrt(std::abs(double(artboard_to_first.getScaleX()) * artboard_to_first.getScaleY() -
                                            double(artboard_to_first.getSkewX()) * artboard_to_first.getSkewY()));
    add_flare_lights(*canvas, flare, pass.lights, key.lights, artboard_to_first, units, metrics);
  }

  // Halving with a linear read is a 2x2 box: no highlight falls between the samples.
  auto current = first->makeImageSnapshot();
  const auto halve = [&](const sk_sp<SkImage>& from, int width, int height) -> sk_sp<SkImage> {
    auto target = surface.makeSurface(working_surface_info(width, height));
    if (!target) {
      ++metrics.effect_surface_failures;
      return nullptr;
    }
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    target->getCanvas()->drawImageRect(from, SkRect::MakeIWH(width, height), SkSamplingOptions(SkFilterMode::kLinear), &paint);
    ++metrics.draw_calls;
    return target->makeImageSnapshot();
  };
  while (current && current->width() > work_width * 3 / 2) {
    current = halve(current, std::max((current->width() + 1) / 2, work_width), std::max((current->height() + 1) / 2, work_height));
  }
  if (!current) return false;
  out.key = key;
  out.levels[0] = current;
  for (std::size_t level = 1; level < kLevels; ++level) {
    const auto& previous = out.levels[level - 1];
    out.levels[level] = halve(previous, std::max((previous->width() + 1) / 2, 1), std::max((previous->height() + 1) / 2, 1));
    if (!out.levels[level]) return false;
  }
  return true;
}
} // namespace

void draw_lens_flare_image_ghosts(SkSurface& surface, SkCanvas& canvas, const core::EvaluatedEffect& effect,
                                  const core::EvaluatedLensFlare& flare, const LensFlareImageGhostPass& pass,
                                  SceneDrawMetrics& metrics) {
  const int stage_width = pass.input ? pass.input->width() : surface.width();
  const int stage_height = pass.input ? pass.input->height() : surface.height();
  if (stage_width <= 0 || stage_height <= 0) return;
  // Reflections are soft: a bounded buffer holds them, so a 4K stage costs what a small one does.
  const int long_side = pass.quality == core::EvaluationQuality::final ? 1920 : 1024;
  const double reduce = std::min(double(long_side) / double(std::max(stage_width, stage_height)), 1.);
  const int width = std::max(int(std::lround(stage_width * reduce)), 1);
  const int height = std::max(int(std::lround(stage_height * reduce)), 1);
  auto buffer = surface.makeSurface(working_surface_info(width, height));
  if (!buffer) {
    ++metrics.effect_surface_failures;
    return;
  }
  auto* target = buffer->getCanvas();
  target->clear(SK_ColorTRANSPARENT);

  SkMatrix artboard_to_work = SkMatrix::Scale(float(width) / float(stage_width), float(height) / float(stage_height));
  artboard_to_work.preConcat(pass.to_pixels);
  SkMatrix work_to_artboard;
  if (!artboard_to_work.invert(&work_to_artboard)) return;
  const double units = std::sqrt(std::abs(double(artboard_to_work.getScaleX()) * artboard_to_work.getScaleY() -
                                          double(artboard_to_work.getSkewX()) * artboard_to_work.getSkewY()));
  const double half_diagonal = std::max(.5 * std::hypot(flare.frame.width, flare.frame.height) * units, 1.);
  const auto pivot = artboard_to_work.mapPoint(SkPoint::Make(float(flare.center.x), float(flare.center.y)));

  const int tap_count = pass.quality == core::EvaluationQuality::final ? kTapsFinal : kTapsLive;
  auto& effect_runtime = reflection_effect(tap_count);
  const auto transparent = SkShaders::Color(SK_ColorTRANSPARENT);
  const auto dirt = pass.dirt ? pass.dirt->makeWithLocalMatrix(artboard_to_work) : nullptr;
  std::vector<Highlights> highlights;
  highlights.reserve(4);
  const auto highlights_for = [&](const core::LensFlareInstance& ghost) -> const Highlights* {
    // A Bright Spots flare's lights are already in the image.
    const double lights = flare.spots ? 0. : ghost.flare_lights;
    const HighlightKey key{ghost.threshold, ghost.knee, ghost.recovery, lights, ghost.source_mask};
    for (const auto& held : highlights)
      if (held.key == key) return &held;
    if (highlights.size() == highlights.capacity()) highlights.pop_back();
    Highlights fresh;
    if (!make_highlights(surface, effect, flare, pass, key, width, height, fresh, metrics)) return nullptr;
    highlights.push_back(std::move(fresh));
    return &highlights.back();
  };

  for (const auto& ghost : flare.instances) {
    if (ghost.kind != core::LensFlareInstanceKind::image_ghost) continue;
    const auto* held = highlights_for(ghost);
    if (!held) continue;
    const auto color = working_color(ghost.color);
    const auto far = working_color(ghost.far_color);
    const float energy = float(ghost.energy) * color.fA;

    // The scattered light spreads from the highlights themselves.
    if (ghost.veil > 0) {
      const auto near = lens_flare_blurred(surface, held->levels[2], float(.03 * half_diagonal * .25), 1, metrics);
      const auto wide = lens_flare_blurred(surface, held->levels[4], float(.2 * half_diagonal * .0625), 1, metrics);
      if (near && wide) {
        static SkRuntimeEffect& veil_effect = effect_of(kVeil);
        const SkSamplingOptions linear(SkFilterMode::kLinear);
        const auto near_local = SkMatrix::Scale(float(width) / float(near->width()), float(height) / float(near->height()));
        const auto wide_local = SkMatrix::Scale(float(width) / float(wide->width()), float(height) / float(wide->height()));
        SkRuntimeShaderBuilder builder(sk_ref_sp(&veil_effect));
        builder.child("near") = near->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, linear, &near_local);
        builder.child("wide") = wide->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, linear, &wide_local);
        const float amount = float(ghost.veil) * energy;
        builder.uniform("tint") = SkV3{color.fR * amount, color.fG * amount, color.fB * amount};
        SkPaint paint;
        paint.setShader(builder.makeShader());
        target->drawRect(SkRect::MakeIWH(width, height), paint);
        ++metrics.draw_calls;
      }
    }

    const double magnification = ghost.magnification;
    const double size = std::abs(magnification);
    const double radius = std::max(ghost.radius * units, .5);
    const auto taps = make_taps(ghost, tap_count);
    // Read the level whose texels the aperture's samples just cover, or lamps turn into dots.
    const double spacing = (radius / std::max(size, .02)) * 3. / std::sqrt(double(tap_count));
    const auto level = std::size_t(std::clamp(std::lround(std::log2(std::max(spacing, 1.))), 0L, long(kLevels - 1)));
    const auto& image = held->levels[level];
    const auto bright_local = SkMatrix::Scale(float(width) / float(image->width()), float(height) / float(image->height()));

    const auto center = artboard_to_work.mapPoint(SkPoint::Make(float(ghost.center.x), float(ghost.center.y)));
    const double cos_tilt = std::cos(ghost.tilt) / magnification;
    const double sin_tilt = std::sin(ghost.tilt) / magnification;

    SkRuntimeShaderBuilder builder(sk_ref_sp(&effect_runtime));
    builder.child("bright") = image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear), &bright_local);
    builder.child("dirt") = dirt ? dirt : transparent;
    builder.uniform("taps").set<SkV4>(taps.shape.data(), tap_count);
    builder.uniform("tapColor").set<SkV3>(taps.color.data(), tap_count);
    builder.uniform("center") = SkV2{center.x(), center.y()};
    builder.uniform("pivot") = SkV2{pivot.x(), pivot.y()};
    // Across the line through the Lens Center and the frame's long side, the glass foreshortens.
    const float squash = float(1. / std::max(ghost.anisotropy, .1));
    builder.uniform("map") = SkV4{float(cos_tilt), float(sin_tilt) * squash, float(-sin_tilt), float(cos_tilt) * squash};
    builder.uniform("optics") = SkV3{float(radius), float(ghost.curvature), float(ghost.chroma * .08)};
    builder.uniform("rim") = SkV3{float(ghost.clip * 2.8), float(std::max(ghost.clip_softness, .02)), float(ghost.side)};
    builder.uniform("extent") = SkV2{float(1. / half_diagonal), float(ghost.chroma_growth)};
    builder.uniform("tintNear") = SkV3{color.fR * energy, color.fG * energy, color.fB * energy};
    builder.uniform("tintFar") = SkV3{far.fR * energy, far.fG * energy, far.fB * energy};
    builder.uniform("look") = SkV2{float(ghost.source_color), float(ghost.dirt)};
    builder.uniform("dirtMode") = dirt ? pass.dirt_mode : 0;

    // Only where this reflection of the frame can land.
    const double reach_x = .5 * width * size * (1. + 1.5 * std::abs(ghost.curvature)) * std::max(ghost.anisotropy, 1.) + 2. * radius;
    const double reach_y = .5 * height * size * (1. + 1.5 * std::abs(ghost.curvature)) * std::max(ghost.anisotropy, 1.) + 2. * radius;
    SkPaint paint;
    paint.setShader(builder.makeShader());
    target->drawRect(SkRect::MakeLTRB(float(center.x() - reach_x), float(center.y() - reach_y), float(center.x() + reach_x), float(center.y() + reach_y)), paint);
    ++metrics.draw_calls;
  }

  static SkRuntimeEffect& composite_effect = effect_of(kComposite);
  SkMatrix work_to_stage = SkMatrix::Scale(float(stage_width) / float(width), float(stage_height) / float(height));
  SkRuntimeShaderBuilder builder(sk_ref_sp(&composite_effect));
  builder.child("ghosts") = buffer->makeImageSnapshot()->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear), &work_to_stage);
  SkPaint paint;
  paint.setShader(builder.makeShader());
  paint.setBlender(pass.lights.blender);
  canvas.save();
  canvas.resetMatrix();
  canvas.drawRect(SkRect::MakeIWH(stage_width, stage_height), paint);
  canvas.restore();
  ++metrics.draw_calls;
}
} // namespace vecto::renderer::detail
