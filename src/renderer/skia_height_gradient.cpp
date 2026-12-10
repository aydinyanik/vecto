#include "skia_height_gradient.hpp"
#include "skia_color_adjustment_math.inc"
#include "skia_height_source_sksl.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
constexpr const char* kGradientSource = R"(
  uniform shader image;
  uniform int source;
  float height(float2 p) { return heightSource(float4(image.eval(p)), source); }
  half4 main(float2 p) {
    float a = height(p + float2(-1, -1));
    float b = height(p + float2(0, -1));
    float c = height(p + float2(1, -1));
    float d = height(p + float2(-1, 0));
    float f = height(p + float2(1, 0));
    float g = height(p + float2(-1, 1));
    float h = height(p + float2(0, 1));
    float i = height(p + float2(1, 1));
    return half4((c + 2*f + i - a - 2*d - g) / 8,
                 (g + 2*h + i - a - 2*b - c) / 8, 0, 1);
  }
)";
}  // namespace

sk_sp<SkShader> height_gradient_shader(const sk_sp<SkImage>& input, int source) {
  static const auto runtime = [] {
    const auto text = std::string(kLightAlphaSksl) + kColorAdjustmentMath + kHeightSourceSksl + kGradientSource;
    auto result = SkRuntimeEffect::MakeForShader(SkString(text.c_str()));
    if (!result.effect) std::fprintf(stderr, "Height gradient: %s\n", result.errorText.c_str());
    return std::move(result.effect);
  }();
  if (!runtime || !input) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions{SkFilterMode::kLinear});
  builder.uniform("source") = source;
  return builder.makeShader();
}

sk_sp<SkImage> smoothed_height_gradient(SkSurface& target, const sk_sp<SkImage>& input, int source, double sigma,
                                        SceneDrawMetrics& metrics) {
  const auto gradient = height_gradient_shader(input, source);
  if (!gradient) return nullptr;
  // This is signed data, with no color-space conversion or clamping to 0..1.
  const auto info = SkImageInfo::Make(input->width(), input->height(), kRGBA_F16_SkColorType, kPremul_SkAlphaType);
  auto smoothed = target.makeSurface(info);
  if (!smoothed) return nullptr;
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, info.computeMinByteSize());
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  if (sigma > 0) {
    const auto s = float(std::min(sigma, 1.0e5));
    paint.setImageFilter(SkImageFilters::Blur(s, s, SkTileMode::kDecal, SkImageFilters::Shader(gradient)));
  } else {
    paint.setShader(gradient);
  }
  smoothed->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return smoothed->makeImageSnapshot();
}
}  // namespace vecto::renderer::detail
