#include "skia_display_transform.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "include/core/SkM44.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace vecto::renderer {
namespace {
constexpr const char* kSource = R"(
  uniform shader inputImage;
  uniform shader curve;
  uniform float exposureScale;
  uniform float lastIndex;
  uniform float3 row0;
  uniform float3 row1;
  uniform float3 row2;
  float channel(float linear, int c) {
    float u = pow(clamp(linear, 0, 1), 1.0 / 3.0) * lastIndex;
    float i = min(floor(u), lastIndex - 1);
    float4 a = curve.eval(float2(i + 0.5, 0.5));
    float4 b = curve.eval(float2(i + 1.5, 0.5));
    float t = u - i;
    return c == 0 ? mix(a.r, b.r, t) : (c == 1 ? mix(a.g, b.g, t) : mix(a.b, b.b, t));
  }
  half4 main(float2 p) {
    float4 pixel = float4(inputImage.eval(p));
    float w = lightWeight(pixel);
    if (w <= 0) return half4(pixel);
    float3 x = pixel.rgb / w * exposureScale;
    float3 encoded = float3(channel(dot(row0, x), 0), channel(dot(row1, x), 1),
                            channel(dot(row2, x), 2));
    return half4(half3(encoded * w), half(pixel.a));
  }
)";
}  // namespace

SkiaDisplayTransform::SkiaDisplayTransform(std::shared_ptr<const color::DisplayTransform> transform)
    : transform_(std::move(transform)) {
  constexpr auto size = color::DisplayTransform::kCurveSize;
  if (!transform_ || transform_->curve.size() != size)
    throw std::invalid_argument("A qualified display transform is required");
  auto compiled = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + kSource).c_str()));
  if (!compiled.effect)
    throw std::runtime_error(std::string("Display transform SkSL failed: ") + compiled.errorText.c_str());
  effect_ = std::move(compiled.effect);
  std::vector<float> texels(size * 4);
  for (std::size_t i = 0; i < size; ++i) {
    for (std::size_t c = 0; c < 3; ++c) texels[i * 4 + c] = transform_->curve[i][c];
    texels[i * 4 + 3] = 1.0F;
  }
  const auto source_info = SkImageInfo::Make(static_cast<int>(size), 1, kRGBA_F32_SkColorType, kUnpremul_SkAlphaType);
  const SkPixmap source(source_info, texels.data(), size * 4 * sizeof(float));
  const auto info = source_info.makeColorType(kRGBA_F16_SkColorType);
  std::vector<std::uint16_t> halves(size * 4);
  if (!source.readPixels(info, halves.data(), size * 4 * sizeof(std::uint16_t)))
    throw std::runtime_error("Display transform curve conversion failed");
  curve_ = SkImages::RasterFromPixmapCopy(SkPixmap(info, halves.data(), size * 4 * sizeof(std::uint16_t)));
  if (!curve_) throw std::runtime_error("Display transform curve image failed");
}

sk_sp<SkShader> SkiaDisplayTransform::shader(const sk_sp<SkImage>& input, float exposure) const {
  if (!input) throw std::invalid_argument("Invalid display presentation input or exposure");
  // Untagged images: no Skia color conversion; this adapter owns the encoding.
  return shader(input->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
                                     SkSamplingOptions(SkFilterMode::kNearest)), exposure);
}
sk_sp<SkShader> SkiaDisplayTransform::shader(sk_sp<SkShader> input, float exposure) const {
  if (!input || !std::isfinite(exposure) || exposure < -20 || exposure > 20)
    throw std::invalid_argument("Invalid display presentation input or exposure");
  SkRuntimeEffectBuilder builder(effect_);
  builder.uniform("exposureScale") = std::exp2(exposure);
  builder.uniform("lastIndex") = static_cast<float>(color::DisplayTransform::kCurveSize - 1);
  const auto& m = transform_->to_display;
  builder.uniform("row0") = SkV3{m[0], m[1], m[2]};
  builder.uniform("row1") = SkV3{m[3], m[4], m[5]};
  builder.uniform("row2") = SkV3{m[6], m[7], m[8]};
  const SkSamplingOptions nearest(SkFilterMode::kNearest);
  builder.child("inputImage") = std::move(input);
  builder.child("curve") = curve_->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, nearest);
  return builder.makeShader();
}
}  // namespace vecto::renderer
