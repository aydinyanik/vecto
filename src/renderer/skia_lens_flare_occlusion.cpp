#include "skia_lens_flare_occlusion.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkBlendMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace vecto::renderer::detail {
namespace {
// Occluder scenes draw in world units; the coverage planes are addressed in the flare's
// artboard units. The board's transform (identity in export) maps between them.
void concat_world_to_artboard(SkCanvas& canvas, const core::EvaluatedLensFlare* flare) {
  if (!flare) return;
  const auto to_artboard = core::inverse(flare->artboard_to_world);
  if (!to_artboard) return;
  const auto& m = *to_artboard;
  canvas.concat(SkMatrix::MakeAll(float(m.a), float(m.c), float(m.tx), float(m.b), float(m.d), float(m.ty), 0, 0, 1));
}

// The coverage texture spans the disc's bounding square: 32 texels across is far
// finer than the 32-point pattern needs and costs nothing to draw.
constexpr int kCoverageTexels = 32;
static_assert(core::kLensFlareOcclusionSamples == 32, "the visibility pass reads 32 samples");

// points[j] holds samples 2j (xy) and 2j + 1 (zw) in disc radii; fields[i] holds the
// Field coverage of samples 4i .. 4i + 3.
constexpr const char* kVisibility = R"(
  uniform shader coverage;
  uniform int useCoverage;
  uniform float texels;
  uniform float4 points[16];
  uniform float4 fields[8];

  float blocked(float2 o, float field) {
    float mask = useCoverage != 0 ? float(coverage.eval((o * 0.5 + 0.5) * texels).a) : 0.0;
    return 1.0 - (1.0 - clamp(mask, 0.0, 1.0)) * (1.0 - clamp(field, 0.0, 1.0));
  }

  half4 main(float2 unused) {
    float visible = 0.0;
    float2 centroid = float2(0.0);
    for (int i = 0; i < 8; ++i) {
      float4 a = points[2 * i];
      float4 b = points[2 * i + 1];
      float4 f = fields[i];
      float4 open = 1.0 - float4(blocked(a.xy, f.x), blocked(a.zw, f.y), blocked(b.xy, f.z), blocked(b.zw, f.w));
      visible += open.x + open.y + open.z + open.w;
      centroid += open.x * a.xy + open.y * a.zw + open.z * b.xy + open.w * b.zw;
    }
    float2 offset = visible > 1e-4 ? centroid / visible : float2(0.0);
    return half4(half(visible / 32.0), half(0.5 + 0.5 * offset.x), half(0.5 + 0.5 * offset.y), 1.0);
  }
)";

// Population lights (LF-4a): one texel per light, drawn 16 lights per pass. The
// Mask-object coverage is one texture over all the lights' discs (`coverageMap`:
// its origin in world units and texels per unit); lights[k] = (centre, disc radius),
// fields[8k + j] the Field coverage of light k's samples 4j .. 4j + 3.
constexpr int kPopulationChunk = 16;
constexpr const char* kPopulationVisibility = R"(
  uniform shader coverage;
  uniform int useCoverage;
  uniform int useFields;
  uniform float base;
  uniform float4 coverageMap;
  uniform float4 points[16];
  uniform float4 lights[16];
  uniform float4 fields[128];

  float blocked(float2 w, float field) {
    float mask = useCoverage != 0 ? float(coverage.eval((w - coverageMap.xy) * coverageMap.z).a) : 0.0;
    return 1.0 - (1.0 - clamp(mask, 0.0, 1.0)) * (1.0 - clamp(field, 0.0, 1.0));
  }

  half4 main(float2 p) {
    float local = floor(p.x) - base;
    half4 result = half4(1.0, 0.5, 0.5, 1.0);
    for (int k = 0; k < 16; ++k) {
      if (float(k) != local) continue;
      float4 light = lights[k];
      float visible = 0.0;
      float2 centroid = float2(0.0);
      for (int i = 0; i < 8; ++i) {
        float4 a = points[2 * i];
        float4 b = points[2 * i + 1];
        float4 f = useFields != 0 ? fields[8 * k + i] : float4(0.0);
        float4 open = 1.0 - float4(blocked(light.xy + a.xy * light.z, f.x), blocked(light.xy + a.zw * light.z, f.y),
                                   blocked(light.xy + b.xy * light.z, f.z), blocked(light.xy + b.zw * light.z, f.w));
        visible += open.x + open.y + open.z + open.w;
        centroid += open.x * a.xy + open.y * a.zw + open.z * b.xy + open.w * b.zw;
      }
      float2 offset = visible > 1e-4 ? centroid / visible : float2(0.0);
      result = half4(half(visible / 32.0), half(0.5 + 0.5 * offset.x), half(0.5 + 0.5 * offset.y), 1.0);
    }
    return result;
  }
)";

sk_sp<SkRuntimeEffect> population_visibility_effect() {
  static const auto effect = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(kPopulationVisibility));
    if (!result.effect)
      throw std::runtime_error("Lens Flare population visibility shader unavailable: " +
                               std::string(result.errorText.c_str()));
    return result.effect;
  }();
  return effect;
}

sk_sp<SkRuntimeEffect> visibility_effect() {
  static const auto effect = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(kVisibility));
    if (!result.effect)
      throw std::runtime_error("Lens Flare visibility shader unavailable: " + std::string(result.errorText.c_str()));
    return result.effect;
  }();
  return effect;
}

void add_metrics(SceneDrawMetrics& metrics, const SceneDrawMetrics& drawn) {
  metrics.gpu_readbacks += drawn.gpu_readbacks;
  accumulate_quality_failures(metrics, drawn);
  metrics.effect_surface_allocations += drawn.effect_surface_allocations;
  metrics.effect_stages += drawn.effect_stages;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, drawn.largest_effect_surface_bytes);
}

// The Mask-object occluders' union coverage over the disc's bounding square (world
// units around the light), as a texture shader in texel coordinates.
sk_sp<SkShader> occluder_coverage(SkSurface& surface, const core::EvaluatedEffect& effect,
                                  const core::EvaluatedLensFlare& flare, SceneDrawMetrics& metrics) {
  auto plane = surface.makeSurface(working_surface_info(kCoverageTexels, kCoverageTexels));
  if (!plane) {
    ++metrics.effect_surface_failures;
    return {};
  }
  ++metrics.effect_surface_allocations;
  auto& canvas = *plane->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  const double radius = flare.occlusion.radius;
  const auto texels_per_unit = float(kCoverageTexels / (2 * radius));
  canvas.scale(texels_per_unit, texels_per_unit);
  canvas.translate(float(radius - flare.light.x), float(radius - flare.light.y));
  concat_world_to_artboard(canvas, &flare);
  core::CanvasProjection projection;
  projection.scale = 1;
  projection.device_scale = 1;
  for (const auto& scene : effect.lens_flare_occluder_scenes) {
    if (!scene) continue;
    add_metrics(metrics, draw_evaluated_scene(canvas, *scene, kCoverageTexels, kCoverageTexels, {}, kCoverageTexels,
        kCoverageTexels, 1, nullptr, nullptr, nullptr, false, &projection));
  }
  return plane->makeImageSnapshot()->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
                                                 SkSamplingOptions(SkFilterMode::kLinear));
}
} // namespace

sk_sp<SkShader> lens_flare_visibility(SkSurface& surface, const core::EvaluatedEffect& effect,
                                      const core::EvaluatedLensFlare& flare, SceneDrawMetrics& metrics) {
  const bool masks = !effect.lens_flare_occluder_scenes.empty();
  if ((!masks && !flare.occlusion.fields) || flare.occlusion.radius <= 0 || !core::lens_flare_reacts_to_occlusion(flare))
    return {};
  const auto coverage = masks ? occluder_coverage(surface, effect, flare, metrics) : nullptr;
  if (masks && !coverage) return {};
  auto target = surface.makeSurface(working_surface_info(1, 1));
  if (!target) {
    ++metrics.effect_surface_failures;
    return {};
  }
  ++metrics.effect_surface_allocations;

  std::array<SkV4, 16> points{};
  for (std::size_t j = 0; j < points.size(); ++j) {
    const auto first = core::lens_flare_occlusion_sample(2 * j);
    const auto second = core::lens_flare_occlusion_sample(2 * j + 1);
    points[j] = {float(first.x), float(first.y), float(second.x), float(second.y)};
  }
  std::array<SkV4, 8> fields{};
  const auto& field = flare.occlusion.coverage;
  for (std::size_t i = 0; i < fields.size(); ++i)
    fields[i] = {field[4 * i], field[4 * i + 1], field[4 * i + 2], field[4 * i + 3]};

  SkRuntimeShaderBuilder builder(visibility_effect());
  builder.child("coverage") = coverage ? coverage : SkShaders::Color(SK_ColorTRANSPARENT);
  builder.uniform("useCoverage") = coverage ? 1 : 0;
  builder.uniform("texels") = float(kCoverageTexels);
  builder.uniform("points").set(points.data(), int(points.size()));
  builder.uniform("fields").set(fields.data(), int(fields.size()));
  SkPaint paint;
  paint.setShader(builder.makeShader());
  paint.setBlendMode(SkBlendMode::kSrc);
  target->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return target->makeImageSnapshot()->makeShader(SkSamplingOptions(SkFilterMode::kNearest));
}

namespace {
// The Mask-object occluders' union coverage over every light's disc, as one texture of
// at most 1024 texels a side (`map` receives its world origin and texels per unit).
sk_sp<SkShader> population_coverage(SkSurface& surface, const core::EvaluatedEffect& effect,
                                    const core::EvaluatedLensFlare& flare, SkV4& map, SceneDrawMetrics& metrics) {
  core::Rect box;
  double smallest = 1e300;
  for (const auto& light : flare.lights) {
    const double r = light.occlusion.radius;
    const core::Rect disc{light.position.x - r, light.position.y - r, 2 * r, 2 * r};
    box = box.width <= 0 && box.height <= 0 ? disc : core::Rect{
        std::min(box.x, disc.x), std::min(box.y, disc.y),
        std::max(box.x + box.width, disc.x + disc.width) - std::min(box.x, disc.x),
        std::max(box.y + box.height, disc.y + disc.height) - std::min(box.y, disc.y)};
    smallest = std::min(smallest, r);
  }
  const double span = std::max({box.width, box.height, 1e-6});
  // A disc at least 8 texels across where the texture allows it.
  const double texels_per_unit = std::min(1024. / span, std::max(4. / std::max(smallest, 1e-6), 1. / span));
  map = {float(box.x), float(box.y), float(texels_per_unit), 0};
  return lens_flare_occluder_coverage(surface, effect, box, texels_per_unit, metrics);
}
} // namespace

sk_sp<SkShader> lens_flare_occluder_coverage(SkSurface& surface, const core::EvaluatedEffect& effect, core::Rect box,
                                             double texels_per_unit, SceneDrawMetrics& metrics) {
  const int width = std::clamp(int(std::ceil(box.width * texels_per_unit)), 1, 1024);
  const int height = std::clamp(int(std::ceil(box.height * texels_per_unit)), 1, 1024);
  auto plane = surface.makeSurface(working_surface_info(width, height));
  if (!plane) {
    ++metrics.effect_surface_failures;
    return {};
  }
  ++metrics.effect_surface_allocations;
  auto& canvas = *plane->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.scale(float(texels_per_unit), float(texels_per_unit));
  canvas.translate(float(-box.x), float(-box.y));
  concat_world_to_artboard(canvas, effect.lens_flare_render.data.get());
  core::CanvasProjection projection;
  projection.scale = 1;
  projection.device_scale = 1;
  for (const auto& scene : effect.lens_flare_occluder_scenes) {
    if (!scene) continue;
    add_metrics(metrics, draw_evaluated_scene(canvas, *scene, std::uint32_t(width), std::uint32_t(height), {}, width,
        height, 1, nullptr, nullptr, nullptr, false, &projection));
  }
  return plane->makeImageSnapshot()->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
                                                 SkSamplingOptions(SkFilterMode::kLinear));
}

sk_sp<SkShader> lens_flare_population_visibility(SkSurface& surface, const core::EvaluatedEffect& effect,
                                                 const core::EvaluatedLensFlare& flare, SceneDrawMetrics& metrics) {
  const bool masks = !effect.lens_flare_occluder_scenes.empty();
  const bool fields = std::ranges::any_of(flare.lights, [](const core::LensFlareLight& light) {
    return light.occlusion.fields;
  });
  if ((!masks && !fields) || flare.lights.empty() || !core::lens_flare_reacts_to_occlusion(flare)) return {};
  SkV4 map{};
  const auto coverage = masks ? population_coverage(surface, effect, flare, map, metrics) : nullptr;
  if (masks && !coverage) return {};
  const int count = int(flare.lights.size());
  auto target = surface.makeSurface(working_surface_info(count, 1));
  if (!target) {
    ++metrics.effect_surface_failures;
    return {};
  }
  ++metrics.effect_surface_allocations;

  std::array<SkV4, 16> points{};
  for (std::size_t j = 0; j < points.size(); ++j) {
    const auto first = core::lens_flare_occlusion_sample(2 * j);
    const auto second = core::lens_flare_occlusion_sample(2 * j + 1);
    points[j] = {float(first.x), float(first.y), float(second.x), float(second.y)};
  }
  auto* canvas = target->getCanvas();
  for (int base = 0; base < count; base += kPopulationChunk) {
    std::array<SkV4, kPopulationChunk> lights{};
    std::array<SkV4, kPopulationChunk * 8> field_values{};
    const int chunk = std::min(kPopulationChunk, count - base);
    for (int k = 0; k < chunk; ++k) {
      const auto& light = flare.lights[std::size_t(base + k)];
      lights[std::size_t(k)] = {float(light.position.x), float(light.position.y), float(light.occlusion.radius), 0};
      const auto& field = light.occlusion.coverage;
      for (std::size_t i = 0; i < 8; ++i)
        field_values[std::size_t(k) * 8 + i] = {field[4 * i], field[4 * i + 1], field[4 * i + 2], field[4 * i + 3]};
    }
    SkRuntimeShaderBuilder builder(population_visibility_effect());
    builder.child("coverage") = coverage ? coverage : SkShaders::Color(SK_ColorTRANSPARENT);
    builder.uniform("useCoverage") = coverage ? 1 : 0;
    builder.uniform("useFields") = fields ? 1 : 0;
    builder.uniform("base") = float(base);
    builder.uniform("coverageMap") = map;
    builder.uniform("points").set(points.data(), int(points.size()));
    builder.uniform("lights").set(lights.data(), int(lights.size()));
    builder.uniform("fields").set(field_values.data(), int(field_values.size()));
    SkPaint paint;
    paint.setShader(builder.makeShader());
    paint.setBlendMode(SkBlendMode::kSrc);
    canvas->drawRect(SkRect::MakeXYWH(float(base), 0, float(chunk), 1), paint);
    ++metrics.draw_calls;
  }
  return target->makeImageSnapshot()->makeShader(SkSamplingOptions(SkFilterMode::kNearest));
}
} // namespace vecto::renderer::detail
