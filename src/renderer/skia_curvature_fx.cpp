#include "skia_curvature_fx.hpp"
#include "skia_color_adjustment_math.inc"
#include "skia_effect_parameter.hpp"
#include "skia_height_gradient.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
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

// Curvature is the divergence of the unit normal's X/Y components (twice the mean
// curvature), taken by central differences on stage pixels. Times Radius in stage
// pixels it has no units, so a dome reads the same at every zoom and export size.
namespace vecto::renderer::detail {
namespace {
// The raster-down unit normal's X/Y from the smoothed height gradient: Normal Map's
// normal with Depth as Strength.
constexpr std::string_view kHeightNormal = R"(
  float2 normalXY(float2 q, float slopeScale) {
    float2 slope = float2(gradients.eval(q).rg) * slopeScale;
    return -slope / sqrt(1 + dot(slope, slope));
  }
)";

// The raster-down unit normal's X/Y from tangent-space normal RGB, decoded as Normal
// Map encodes it. Transparent pixels read flat.
constexpr std::string_view kInputNormal = R"(
  float2 normalXY(float2 q, float slopeScale) {
    float4 color = float4(image.eval(q));
    if (lightWeight(color) <= 0) return float2(0);
    float3 rgb = clamp(lightStraight(color), 0, 1);
    float3 normal = float3(encode(rgb.r), encode(rgb.g), encode(rgb.b)) * 2 - 1;
    // OpenGL tangent Y points up, DirectX down like the raster.
    normal.y *= ySign;
    float size = length(normal);
    return size > 0 ? normal.xy / size : float2(0);
  }
)";

constexpr std::string_view kCurvatureMain = R"(
  half4 main(float2 p) {
    float4 color = float4(image.eval(p));
    float weight = lightWeight(color);
    if (weight <= 0) return half4(0);
    float k = max(float(depthMap.eval(p).r), 0) * scale;
    float divergence = .5 * (normalXY(p + float2(1, 0), k).x - normalXY(p - float2(1, 0), k).x +
                             normalXY(p + float2(0, 1), k).y - normalXY(p - float2(0, 1), k).y);
    float radius = max(float(radiusMap.eval(p).r), 0);
    float value = .5 * divergence * radius * max(float(intensityMap.eval(p).r), 0);
    float gray = outputMode == 0 ? clamp(.5 + .5 * value, 0, 1)
                                 : clamp(outputMode == 1 ? value : -value, 0, 1);
    return half4(half3(gray * weight), half(color.a));
  }
)";

constexpr std::string_view kUniforms = R"(
  uniform shader image; uniform shader gradients;
  uniform shader depthMap; uniform shader radiusMap; uniform shader intensityMap;
  uniform float scale; uniform float ySign; uniform int outputMode;
)";

// Field-varied Radius: the gradient smoothed by a ladder of exact Gaussians whose sigmas
// grow geometrically, blended per pixel between the two levels around its sigma. A tap
// based variable blur leaves a faint staircase that the derivative pass amplifies into
// lines; exact levels stay smooth. Up to kLevels separable blurs, no readbacks.
constexpr int kLevels = 8;
constexpr std::string_view kLadderBlend = R"(
  uniform shader level0; uniform shader level1; uniform shader level2; uniform shader level3;
  uniform shader level4; uniform shader level5; uniform shader level6; uniform shader level7;
  uniform shader radius;
  uniform float lowest; uniform float logRatio; uniform int last;
  float4 level(int i, float2 p) {
    if (i <= 0) return float4(level0.eval(p));
    if (i == 1) return float4(level1.eval(p));
    if (i == 2) return float4(level2.eval(p));
    if (i == 3) return float4(level3.eval(p));
    if (i == 4) return float4(level4.eval(p));
    if (i == 5) return float4(level5.eval(p));
    if (i == 6) return float4(level6.eval(p));
    return float4(level7.eval(p));
  }
  half4 main(float2 p) {
    float sigma = max(float(radius.eval(p).r), lowest);
    float t = last > 0 ? clamp(log(sigma / lowest) / logRatio, 0, float(last)) : 0;
    // SkSL has no integer max; last is at least 1 whenever t is above 0.
    int i = int(min(floor(t), max(float(last) - 1, 0)));
    return half4(mix(level(i, p), level(i < last ? i + 1 : last, p), t - float(i)));
  }
)";

sk_sp<SkRuntimeEffect> compile(const std::string& text) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(text.c_str()));
  if (!result.effect) std::fprintf(stderr, "Curvature FX: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}

sk_sp<SkRuntimeEffect> curvature_runtime(std::string_view normal) {
  return compile(std::string(kLightAlphaSksl) + kColorAdjustmentMath + std::string(kUniforms) +
      std::string(normal) + std::string(kCurvatureMain));
}

bool mapped(const core::EvaluatedEffect& effect, std::string_view property) {
  return std::ranges::any_of(effect.parameter_maps, [property](const auto& map) { return map.property == property; });
}

double support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  double result = base;
  for (const auto& map : effect.parameter_maps)
    if (map.property == property) result = std::max(result, map.support);
  return std::max(result, 0.0);
}

double field_minimum(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  double result = base;
  for (const auto& map : effect.parameter_maps)
    if (map.property == property) result = std::min({result, map.support_minimum, map.minimum});
  return result;
}

// The height gradient smoothed by Radius: Normal Map's exact separable Gaussian, or a
// per-pixel blend of a short ladder of them when a Field varies Radius.
sk_sp<SkImage> smoothed_gradient(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  const auto& settings = effect.curvature;
  const int source = int(settings.source);
  if (!mapped(effect, "curvature.radius"))
    return smoothed_height_gradient(target, input, source, settings.radius * scale, metrics);
  static const auto runtime = compile(std::string(kLadderBlend));
  auto radius = effect_parameter(effect, "curvature.radius", settings.radius, bounds, scale, scale);
  if (!runtime || !radius) return nullptr;
  const double smallest = core::kCurvatureFxParameters[1].minimum;
  const double low = std::max(smallest, field_minimum(effect, "curvature.radius", settings.radius)) * scale;
  const double high = std::max(low, support(effect, "curvature.radius", settings.radius) * scale);
  // Sigma steps of at most sqrt(2), or wider when the range needs more than kLevels.
  const double span = std::log(high / low);
  const int last = span <= 1e-6 ? 0 : std::min(kLevels - 1, int(std::ceil(span / std::log(std::sqrt(2.0)))));
  const double log_ratio = last > 0 ? span / last : 1.0;
  SkRuntimeShaderBuilder builder(runtime);
  for (int i = 0; i < kLevels; ++i) {
    const auto name = "level" + std::to_string(i);
    if (i > last) {
      builder.child(name.c_str()) = SkShaders::Color(SK_ColorTRANSPARENT);
      continue;
    }
    const auto level = smoothed_height_gradient(target, input, source, low * std::exp(log_ratio * i), metrics);
    if (!level) return nullptr;
    builder.child(name.c_str()) = level->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  }
  builder.child("radius") = std::move(radius);
  builder.uniform("lowest") = float(low);
  builder.uniform("logRatio") = float(log_ratio);
  builder.uniform("last") = last;
  const auto info = SkImageInfo::Make(input->width(), input->height(), kRGBA_F16_SkColorType, kPremul_SkAlphaType);
  auto surface = target.makeSurface(info);
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, info.computeMinByteSize());
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(builder.makeShader());
  surface->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
} // namespace

sk_sp<SkShader> curvature_fx_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!input || scale <= 0) return nullptr;
  const auto& settings = effect.curvature;
  const bool height = settings.input == core::CurvatureFxInput::height;
  static const auto height_runtime = curvature_runtime(kHeightNormal);
  static const auto normal_runtime = curvature_runtime(kInputNormal);
  const auto& runtime = height ? height_runtime : normal_runtime;
  if (!runtime) return nullptr;

  const auto parameter = [&](std::string_view property, double base, double multiplier) {
    return effect_parameter(effect, property, base, bounds, scale, multiplier);
  };
  sk_sp<SkShader> gradients = SkShaders::Color(SK_ColorTRANSPARENT);
  if (height) {
    const auto smoothed = smoothed_gradient(target, effect, bounds, scale, input, metrics);
    if (!smoothed) return nullptr;
    gradients = smoothed->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
        SkSamplingOptions{SkFilterMode::kLinear});
  }
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("image") = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions{SkFilterMode::kLinear});
  builder.child("gradients") = std::move(gradients);
  builder.child("depthMap") = parameter("curvature.depth", settings.depth, 1);
  builder.child("radiusMap") = parameter("curvature.radius", settings.radius, scale);
  builder.child("intensityMap") = parameter("curvature.intensity", settings.intensity, 1);
  builder.uniform("scale") = float(scale);
  builder.uniform("ySign") = settings.convention == core::NormalMapConvention::opengl ? -1.f : 1.f;
  builder.uniform("outputMode") = int(settings.output);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
