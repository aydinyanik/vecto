#include "skia_invert_colors.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"

#include <cstdio>
#include <string>

namespace vecto::renderer::detail {

sk_sp<SkShader> invert_colors_shader(const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, const sk_sp<SkImage>& input) {
  // Complement straight, bounded encoded-sRGB, then blend each channel in the
  // linear working space. Alpha is coverage: it never uses a transfer curve.
  static const auto runtime = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + R"(
      uniform shader image; uniform shader red; uniform shader green;
      uniform shader blue; uniform shader alpha;
      uniform int together;
      uniform float4 domain;
      float encode(float c) {
        c = clamp(c, 0, 1);
        return c <= .0031308 ? 12.92*c : 1.055*pow(c, 1.0/2.4)-.055;
      }
      float decode(float c) {
        return c <= .04045 ? c/12.92 : pow((c+.055)/1.055, 2.4);
      }
      float invert(float c, float amount) {
        return mix(c, decode(1-encode(c)), clamp(amount, 0, 1));
      }
      half4 main(float2 p) {
        float4 source = float4(image.eval(p));
        // Only the finite incoming stage is invertible. Allocation padding must
        // stay transparent, including the larger padding at drag resolution.
        if (p.x < domain.x || p.y < domain.y || p.x >= domain.z || p.y >= domain.w) return half4(source);
        float a = clamp(source.a, 0, 1);
        float resultAlpha = together != 0 ? a : mix(a, 1-a, clamp(float(alpha.eval(p).r), 0, 1));
        // Zero-alpha light keeps its weight unless Alpha inversion assigns more coverage.
        float w = lightWeight(float4(source.rgb, a)), light = a > 0 ? 0.0 : w;
        if (max(resultAlpha, light) <= 0) return half4(0);
        float3 c = w > 0 ? source.rgb/w : float3(0);
        float3 result = float3(invert(c.r, float(red.eval(p).r)),
            invert(c.g, float(green.eval(p).r)), invert(c.b, float(blue.eval(p).r)));
        return half4(result*max(resultAlpha, light), resultAlpha);
      }
    )").c_str()));
    if (!compiled.effect) std::fprintf(stderr, "Invert Colors shader: %s\n", compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime || !input) return nullptr;
  const auto& settings = effect.invert_colors;
  const bool together = settings.channels == core::InvertColorsChannels::together;
  const auto parameter = [&](const char* property, double value) {
    return effect_parameter(effect, property, value, bounds, raster_scale);
  };
  const auto rgb = parameter("invert_colors.amount", settings.amount);
  auto red = together ? rgb : parameter("invert_colors.red", settings.red);
  auto green = together ? rgb : parameter("invert_colors.green", settings.green);
  auto blue = together ? rgb : parameter("invert_colors.blue", settings.blue);
  auto alpha = together ? rgb : parameter("invert_colors.alpha", settings.alpha);
  if (!red || !green || !blue || !alpha) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = input->makeShader(SkSamplingOptions{});
  builder.child("red") = std::move(red);
  builder.child("green") = std::move(green);
  builder.child("blue") = std::move(blue);
  builder.child("alpha") = std::move(alpha);
  builder.uniform("together") = together ? 1 : 0;
  const auto domain = effect.invert_colors_source_bounds.empty() ? source_bounds : effect.invert_colors_source_bounds;
  builder.uniform("domain") = SkV4{float((domain.x-bounds.x)*raster_scale), float((domain.y-bounds.y)*raster_scale),
      float((domain.x+domain.width-bounds.x)*raster_scale), float((domain.y+domain.height-bounds.y)*raster_scale)};
  return builder.makeShader();
}

} // namespace vecto::renderer::detail
