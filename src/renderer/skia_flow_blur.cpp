#include "skia_flow_blur.hpp"
#include "skia_flow_analysis.hpp"
#include "skia_refinement_yield.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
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
#include <optional>
#include <string>

namespace vecto::renderer::detail {
namespace {
#include "skia_effect_blur_sampling.inc"
sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Flow Blur: %s\n", result.errorText.c_str());
  return result.effect;
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear)) : nullptr;
}
sk_sp<SkImage> render(SkSurface& target, const sk_sp<SkShader>& shader,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  auto surface = target.makeSurface(working_surface_info(input->width(), input->height()));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  // A Final refinement draws the pass in bands that yield to input (skia_refinement_yield.hpp).
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader);
  draw_paint_in_bands(*surface->getCanvas(), paint, input->width(), input->height(), "flow_guide.pass");
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
constexpr auto flow_source = R"(
  uniform shader samples; uniform shader guide; uniform shader original;
  uniform shader lengthMap; uniform shader protectionMap;
  uniform int stepLimit; uniform float pixelScale;
  float3 signal(float4 c) {
    float3 rgb = lightStraight(c, 0.00001);
    return rgb / (1 + abs(rgb));
  }
  // The tensor encodes an unoriented axis. Choose the sign nearest the previous
  // tangent at every step so the +/-pi seam never reverses a streamline.
  float3 tangent(float2 p, float2 previous) {
    float3 t = float3(guide.eval(p).rgb);
    float delta = length(float2(t.x-t.y, 2*t.z));
    if (delta < 1e-8) return float3(previous, 0);
    float angle = 0.5 * atan(2*t.z, t.x-t.y) + 1.57079632679;
    float2 direction = float2(cos(angle), sin(angle));
    if (dot(direction, previous) < 0) direction = -direction;
    return float3(direction, clamp(delta / max(t.x+t.y, 1e-8), 0, 1));
  }
  float4 main(float2 p) {
    float4 center = samples.eval(p);
    float span = max(0, lengthMap.eval(p).r) * 0.5;
    float centerWeight = lightWeight(center);
    if (span < 0.001 || centerWeight <= 0.0) return center;
    float3 initial = tangent(p, float2(1,0));
    // Flat and directionally ambiguous areas should not acquire arbitrary streaks.
    span *= smoothstep(0.01, 0.2, initial.z);
    if (span < 0.001) return center;
    float count = min(float(stepLimit), max(1, ceil(span / max(0.5, pixelScale))));
    float ds = span / count;
    float protection = clamp(protectionMap.eval(p).r, 0, 1);
    float3 reference = signal(original.eval(p));
    float4 total = center;
    float totalWeight = centerWeight;
    for (int side = 0; side < 2; ++side) {
      float2 q = p;
      float2 previous = initial.xy * (side == 0 ? 1 : -1);
      for (int i = 0; i < 128; ++i) {
        if (float(i) >= count) break;
        float3 start = tangent(q, previous);
        if (start.z < 0.01) break;
        // Midpoint integration follows bending features instead of a straight
        // ray with a locally selected angle. Flow is re-read along the path.
        float3 mid = tangent(q + start.xy * (0.5*ds), start.xy);
        if (mid.z < 0.01) break;
        q += mid.xy * ds; previous = mid.xy;
        float4 source = original.eval(q);
        if (lightWeight(source, 0.00001) < 0.00001) break; // Never jump across transparent gaps.
        float3 difference = signal(source) - reference;
        float rangeWeight = exp(-64 * protection * dot(difference,difference));
        if (rangeWeight < 0.001) break;
        float distance = (float(i)+1) / count;
        float weight = exp(-2*distance*distance) * rangeWeight;
        float4 s = float4(samples.eval(q));
        total += s * weight; totalWeight += lightWeight(s) * weight;
      }
    }
    // Preserve source coverage. Covered neighbors supply color without dark
    // fringes; signed/HDR colors remain untouched by the analysis compression.
    // Weights equal alpha for covered pixels, so zero-alpha light blurs too.
    return float4(total.rgb * (centerWeight / totalWeight), center.a);
  }
)";
} // namespace

sk_sp<SkImage> image_flow_guide(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics,
    std::string_view radius_property, double base_radius) {
  const auto tensor_runtime = image_structure_tensor_runtime();
  if (!input || !tensor_runtime) return nullptr;
  SkRuntimeEffectBuilder tensor_builder(tensor_runtime);
  tensor_builder.child("inputImage") = raw(input);
  const auto tensor = render(target, tensor_builder.makeShader(), input, metrics);
  const auto radius = effect_parameter(effect, radius_property, base_radius, bounds, scale, scale);
  if (!tensor || !radius) return nullptr;
  double support = base_radius;
  for (const auto& map : effect.parameter_maps) if (map.property == radius_property) support = map.support;
  const int taps = quality == core::EvaluationQuality::interactive ? 5 : quality == core::EvaluationQuality::preview ? 7 : 9;
  const auto pyramid = field_blur_pyramid(target, tensor, support * scale, taps, metrics);
  static const auto smooth = compile(field_blur_sampling_source() + R"(
    uniform shader radius; uniform int taps;
    float4 main(float2 p) { return float4(variable_gaussian(p, radius.eval(p).r, taps)); }
  )");
  if (!pyramid || !smooth) return nullptr;
  SkRuntimeEffectBuilder builder(smooth); pyramid->bind(builder);
  builder.child("radius") = radius; builder.uniform("taps") = taps;
  return render(target, builder.makeShader(), input, metrics);
}
sk_sp<SkImage> flow_blur_guide(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  return image_flow_guide(target, effect, bounds, scale, quality, input, metrics,
      "flow_blur.scale", effect.flow_blur.scale);
}
sk_sp<SkShader> flow_blur_shader(const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& samples,
    const sk_sp<SkImage>& guide, const sk_sp<SkImage>& original) {
  if (!samples) return nullptr;
  if (!guide) return raw(samples); // Exact zero-length bypass, including all color modes.
  static const auto runtime = compile(std::string(kLightAlphaSksl) + flow_source);
  if (!runtime || !original) return nullptr;
  const auto length = effect_parameter(effect, "flow_blur.length", effect.flow_blur.length, bounds, scale, scale);
  const auto protection = effect_parameter(effect, "flow_blur.edge_protection", effect.flow_blur.edge_protection, bounds, scale);
  if (!length || !protection) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("samples") = raw(samples); builder.child("guide") = raw(guide); builder.child("original") = raw(original);
  builder.child("lengthMap") = length; builder.child("protectionMap") = protection;
  builder.uniform("pixelScale") = float(scale);
  builder.uniform("stepLimit") = quality == core::EvaluationQuality::interactive ? 32 :
      quality == core::EvaluationQuality::preview ? 64 : 128;
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
