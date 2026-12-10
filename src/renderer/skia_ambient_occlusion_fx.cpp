#include "skia_ambient_occlusion_fx.hpp"
#include "skia_color_adjustment_math.inc"
#include "skia_effect_parameter.hpp"
#include "skia_height_source_sksl.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>

// Ambient Occlusion runs at the stage resolution. A height pass decodes the Source
// Channel; the shared blur pyramid prefilters that height once per octave of the
// largest reach. The shading pass walks Directions evenly spaced rays per pixel with
// samples spaced geometrically (two per octave, anchored at Distance), each reading the
// pyramid level that matches the gap to the previous sample, and accumulates the rise
// of the horizon sine weighted by Falloff (horizon-based occlusion).
namespace vecto::renderer::detail {
namespace {
// The shared Field-driven blur pyramid (also used by Gaussian Blur and Sharpen).
#include "skia_effect_blur_sampling.inc"

constexpr int kMaxSteps = 40;  // The shading loop bound below.
constexpr double kStepRatio = std::numbers::sqrt2;

constexpr std::string_view kHeightSource = R"(
  uniform shader source; uniform int channel;
  half4 main(float2 p) { return half4(half(heightSource(float4(source.eval(p)), channel)), 0, 0, 1); }
)";

constexpr std::string_view kShadeSource = R"(
  uniform shader sourceImage;
  uniform shader depthMap; uniform shader reachMap; uniform shader directionMap;
  uniform shader falloffMap; uniform shader intensityMap;
  uniform float pixelScale; uniform float maxDirections; uniform float ratio;
  float heightAt(float2 q, float lod) {
    int level = int(floor(lod));
    float f = lod - float(level);
    float h = float(blur_level(q, level).r);
    if (f > 0) h = mix(h, float(blur_level(q, level + 1).r), f);
    return h;
  }
  half4 main(float2 p) {
    float4 color = float4(sourceImage.eval(p));
    float weight = lightWeight(color);
    if (weight <= 0) return half4(0);
    float depth = max(float(depthMap.eval(p).r), 0);
    float reach = max(float(reachMap.eval(p).r), .001);
    float count = min(clamp(floor(float(directionMap.eval(p).r) + .5), 4, 32), maxDirections);
    float falloff = clamp(float(falloffMap.eval(p).r), 0, 1);
    float intensity = clamp(float(intensityMap.eval(p).r), 0, 4);
    // Steps anchored at the reach: the outermost sample sits at Distance and the
    // innermost about one pixel out. A new innermost sample fades in as Distance grows.
    float octaves = log(reach) / log(ratio);
    float steps = octaves > 0 ? min(floor(octaves) + 1, 40) : 1;
    float first = reach / pow(ratio, steps - 1);
    float fade = steps > 1 ? fract(octaves) : 1;
    float h0 = float(image.eval(p).r) * depth;
    // Each sample reads the level of half the gap to the previous one: sharper than the
    // gap itself, so walls between samples are not averaged away.
    float footprint = .5 * (1 - 1 / ratio);
    float total = 0;
    for (int d = 0; d < 32; ++d) {
      if (float(d) < count) {
        float angle = 6.28318530718 * float(d) / count;
        float2 direction = float2(cos(angle), sin(angle));
        float horizon = 0, occlusion = 0, s = first;
        for (int k = 0; k < 40; ++k) {
          if (float(k) < steps) {
            float lod = clamp(log2(max(s * footprint, 1)), 0, float(blurLastLevel));
            float rise = heightAt(p + direction * s, lod) * depth - h0;
            float run = s / pixelScale;
            float sine = rise > 0 ? rise / sqrt(rise * rise + run * run) : 0;
            if (k == 0) sine *= fade;
            if (sine > horizon) {
              occlusion += (sine - horizon) * (1 - falloff * s / reach);
              horizon = sine;
            }
            s *= ratio;
          }
        }
        total += occlusion;
      }
    }
    float open = clamp(1 - intensity * total / count, 0, 1);
    return half4(half3(open * weight), half(color.a));
  }
)";

sk_sp<SkRuntimeEffect> compile(const std::string& body) {
  const auto text = std::string(kLightAlphaSksl) + kColorAdjustmentMath + kHeightSourceSksl + body;
  auto result = SkRuntimeEffect::MakeForShader(SkString(text.c_str()));
  if (!result.effect) std::fprintf(stderr, "Ambient Occlusion FX: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}

double support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  double result = base;
  for (const auto& map : effect.parameter_maps)
    if (map.property == property) result = std::max(result, map.support);
  return std::max(result, 0.0);
}
} // namespace

int ambient_occlusion_steps(double reach_pixels) noexcept {
  const double octaves = std::log(std::max(reach_pixels, 1e-3)) / std::log(kStepRatio);
  return octaves > 0 ? std::min(int(std::floor(octaves + 1e-9)) + 1, kMaxSteps) : 1;
}

sk_sp<SkShader> ambient_occlusion_fx_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!input || scale <= 0) return nullptr;
  const auto& settings = effect.ambient_occlusion;
  static const auto height_runtime = compile(std::string(kHeightSource));
  static const auto shade_runtime = compile(field_blur_sampling_source() + std::string(kShadeSource));
  if (!height_runtime || !shade_runtime) return nullptr;

  auto heights = target.makeSurface(working_surface_info(input->width(), input->height()));
  if (!heights) return nullptr;
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
      std::size_t(input->width()) * std::size_t(input->height()) * working_surface_bytes_per_pixel());
  SkRuntimeShaderBuilder height_builder(height_runtime);
  height_builder.child("source") = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  height_builder.uniform("channel") = int(settings.source);
  SkPaint height_paint;
  height_paint.setBlendMode(SkBlendMode::kSrc);
  height_paint.setShader(height_builder.makeShader());
  heights->getCanvas()->drawPaint(height_paint);
  ++metrics.draw_calls;
  const auto height_image = heights->makeImageSnapshot();
  if (!height_image) return nullptr;

  // The coarsest level matches the footprint of the outermost sample at the largest reach.
  const double reach = support(effect, "ambient_occlusion.distance", settings.distance) * scale;
  const double widest = std::max(1.0, reach * .5 * (1 - 1 / kStepRatio));
  const auto pyramid = field_blur_pyramid(target, height_image, widest, 3, metrics);
  if (!pyramid) return nullptr;

  const auto parameter = [&](std::string_view property, double base, double multiplier = 1) {
    return effect_parameter(effect, property, base, bounds, scale, multiplier);
  };
  SkRuntimeShaderBuilder builder(shade_runtime);
  pyramid->bind(builder);
  builder.child("sourceImage") = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  builder.child("depthMap") = parameter("ambient_occlusion.depth", settings.depth);
  builder.child("reachMap") = parameter("ambient_occlusion.distance", settings.distance, scale);
  builder.child("directionMap") = parameter(core::kAmbientOcclusionDirectionsProperty, double(settings.directions));
  builder.child("falloffMap") = parameter("ambient_occlusion.falloff", settings.falloff);
  builder.child("intensityMap") = parameter("ambient_occlusion.intensity", settings.intensity);
  builder.uniform("pixelScale") = float(scale);
  builder.uniform("maxDirections") = float(quality == core::EvaluationQuality::interactive
      ? core::kAmbientOcclusionInteractiveDirections : core::kAmbientOcclusionMaxDirections);
  builder.uniform("ratio") = float(kStepRatio);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
