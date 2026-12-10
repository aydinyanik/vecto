#include "skia_distance_fx.hpp"
#include "skia_bevel_distance.hpp"
#include "skia_color_adjustment_math.inc"
#include "skia_effect_parameter.hpp"
#include "skia_height_source_sksl.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_profile_lut.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

// Distance works in two resolutions, like Stroke FX. A bounded "work" raster holds a
// one-pixel coverage ramp whose half-coverage contour is where the Source Channel
// crosses Threshold, and the shared GPU jump flood of its subpixel edge, limited to
// the largest Distance. The final pass runs at the stage resolution: it reads the edge
// distance, the side from the coverage, the per-pixel Distance and Bands, and maps
// the normalized distance through Falloff into opaque gray.
namespace vecto::renderer::detail {
namespace {
// Coverage relative to Threshold: the signed distance to the crossing, estimated
// from the local slope, as a one-pixel ramp. Flat areas read fully in or out.
constexpr std::string_view kMaskSource = R"(
  uniform shader image; uniform shader threshold;
  uniform float invScale; uniform int source;
  float level(float2 f) { return heightSource(float4(image.eval(f)), source); }
  half4 main(float2 q) {
    float2 f = q * invScale;
    float step = max(invScale, 1);
    float t = clamp(float(threshold.eval(f).r), .002, .998);
    float v = level(f);
    float2 slope = float2(level(f + float2(step, 0)) - level(f - float2(step, 0)),
                          level(f + float2(0, step)) - level(f - float2(0, step))) / (2 * step);
    // Stage-pixel slope to work-pixel slope.
    float perWork = length(slope) * invScale;
    float signedWork = (v - t) / max(perWork, .0001);
    return half4(clamp(signedWork + .5, 0, 1));
  }
)";

constexpr std::string_view kShadeSource = R"(
  uniform shader seeds; uniform shader mask; uniform shader falloff;
  uniform shader reachMap; uniform shader bands;
  uniform float workScale; uniform int side;
  float2 seedPos(float4 s) { return (s.rg * 512 + float2(s.b, (s.a - .5) * 2)) * 8; }
  float curve(float t) { return float(falloff.eval(float2(.5 + clamp(t, 0, 1) * 1023, .5)).r); }
  half4 main(float2 p) {
    float reach = max(float(reachMap.eval(p).r), .001);
    float2 q = p * workScale;
    float4 seed = float4(seeds.eval(q));
    float edge = seed.a > 0 ? length(seedPos(seed) - q) / workScale : 1e9;
    bool inside = float(mask.eval(q).a) >= .5;
    float n;
    float rate = 1 / reach;
    if (side == 2) {
      n = .5 + .5 * clamp((inside ? edge : -edge) / reach, -1, 1);
      rate *= .5;
    } else {
      n = inside == (side == 1) ? clamp(edge / reach, 0, 1) : 0;
    }
    float value = curve(n);
    float count = clamp(floor(float(bands.eval(p).r) + .5), 0, 64);
    if (count > 0) {
      // Even hard steps of the result, each resolved across one pixel.
      float h = clamp(rate, 1. / 1023, .05);
      float perPixel = abs(curve(n + h) - curve(n - h)) / (2 * h) * rate * count;
      float halfWidth = max(perPixel * .5, .00001);
      float g = value * count;
      if (g >= count - .0001) {
        value = 1;
      } else {
        float level = floor(g), within = g - level;
        float stepped = level + smoothstep(1 - halfWidth, 1 + halfWidth, within) -
            (1 - smoothstep(-halfWidth, halfWidth, within));
        value = clamp(stepped / count, 0, 1);
      }
    }
    return half4(half3(value), 1);
  }
)";

sk_sp<SkRuntimeEffect> compile(std::string_view source) {
  const auto text = std::string(kLightAlphaSksl) + kColorAdjustmentMath + kHeightSourceSksl + std::string(source);
  auto result = SkRuntimeEffect::MakeForShader(SkString(text.c_str()));
  if (!result.effect) std::fprintf(stderr, "Distance FX: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}

double support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  double result = base;
  for (const auto& map : effect.parameter_maps)
    if (map.property == property) result = std::max(result, map.support);
  return std::max(result, 0.0);
}

// The work raster's pixel budget; the flood and coverage live there.
double pixel_budget(core::EvaluationQuality quality) noexcept {
  switch (quality) {
    case core::EvaluationQuality::interactive: return 4.0 * 1024 * 1024;
    case core::EvaluationQuality::preview: return 8.0 * 1024 * 1024;
    case core::EvaluationQuality::final: break;
  }
  return 16.0 * 1024 * 1024;
}
} // namespace

sk_sp<SkShader> distance_fx_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!input || scale <= 0) return nullptr;
  const auto& settings = effect.distance;
  static const auto mask_runtime = compile(kMaskSource);
  static const auto shade_runtime = compile(kShadeSource);
  if (!mask_runtime || !shade_runtime) return nullptr;
  const auto falloff = profile_lut_shader(settings.falloff, [](double x) { return x; });
  if (!falloff) return nullptr;

  const auto parameter = [&](std::string_view property, double base, double multiplier) {
    return effect_parameter(effect, property, base, bounds, scale, multiplier);
  };
  const double stage_pixels = double(input->width()) * input->height();
  const double work_scale = std::min(1.0, std::sqrt(pixel_budget(quality) / std::max(stage_pixels, 1.0)));
  const int width = std::max(1, int(std::ceil(input->width() * work_scale)));
  const int height = std::max(1, int(std::ceil(input->height() * work_scale)));

  auto mask_surface = target.makeSurface(working_info(width, height));
  if (!mask_surface) return nullptr;
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes =
      std::max(metrics.largest_effect_surface_bytes, std::size_t(width) * std::size_t(height) * 8);
  SkRuntimeShaderBuilder mask_builder(mask_runtime);
  mask_builder.child("image") = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  mask_builder.child("threshold") = parameter("distance.threshold", settings.threshold, 1);
  mask_builder.uniform("invScale") = float(1 / work_scale);
  mask_builder.uniform("source") = int(settings.source);
  SkPaint mask_paint;
  mask_paint.setBlendMode(SkBlendMode::kSrc);
  mask_paint.setShader(mask_builder.makeShader());
  mask_surface->getCanvas()->drawPaint(mask_paint);
  ++metrics.draw_calls;
  const auto mask = mask_surface->makeImageSnapshot();

  // Field-varied Distance bounds the flood by the largest value it can reach.
  const double reach = support(effect, "distance.distance", settings.distance) * scale;
  const double range = reach * work_scale + 4;
  const auto seeds = bevel_distance_image(target, mask, false, metrics, double(width) * height + 1, range).image;
  if (!seeds) return nullptr;

  SkRuntimeShaderBuilder builder(shade_runtime);
  builder.child("seeds") = seeds->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  builder.child("mask") = mask->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("falloff") = falloff;
  builder.child("reachMap") = parameter("distance.distance", settings.distance, scale);
  builder.child("bands") = parameter(core::kDistanceBandsProperty, double(settings.bands), 1);
  builder.uniform("workScale") = float(work_scale);
  builder.uniform("side") = int(settings.side);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
