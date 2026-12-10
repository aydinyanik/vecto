#include "skia_proof_transform.hpp"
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
  uniform shader lut;
  uniform float size;
  uniform float zeroNode;
  uniform float stepsPerUnit;
  uniform float domainMin;
  uniform float domainMax;
  uniform float4 warning;
  uniform float proofColors;
  float scbrt(float x) {
    float c = clamp(x, domainMin, domainMax);
    return sign(c) * pow(abs(c), 1.0 / 3.0);
  }
  float4 node(float r, float g, float b) { return lut.eval(float2(r + b * size + 0.5, g + 0.5)); }
  half4 main(float2 p) {
    float4 pixel = float4(inputImage.eval(p));
    float w = lightWeight(pixel);
    if (w <= 0) return half4(pixel);
    float3 x = pixel.rgb / w;
    float3 u = clamp(zeroNode + float3(scbrt(x.r), scbrt(x.g), scbrt(x.b)) * stepsPerUnit, 0, size - 1);
    float3 i = min(floor(u), float3(size - 2));
    float3 t = u - i;
    float4 v = mix(
        mix(mix(node(i.r, i.g, i.b), node(i.r + 1, i.g, i.b), t.r),
            mix(node(i.r, i.g + 1, i.b), node(i.r + 1, i.g + 1, i.b), t.r), t.g),
        mix(mix(node(i.r, i.g, i.b + 1), node(i.r + 1, i.g, i.b + 1), t.r),
            mix(node(i.r, i.g + 1, i.b + 1), node(i.r + 1, i.g + 1, i.b + 1), t.r), t.g), t.b);
    float3 proofed = proofColors > 0.5 ? v.rgb * v.rgb * v.rgb : x;
    if (warning.a > 0.5 && v.a >= 0.5) proofed = warning.rgb;
    return half4(half3(proofed * w), half(pixel.a));
  }
)";
}  // namespace

SkiaProofTransform::SkiaProofTransform(color::ProofPresentation presentation)
    : presentation_(std::move(presentation)) {
  constexpr auto size = color::ProofLut::kSize;
  const auto& lut = presentation_.lut;
  if (!lut || lut->texels.size() != size * size * size)
    throw std::invalid_argument("A qualified proof LUT is required");
  for (float c : presentation_.warning_color)
    if (!std::isfinite(c)) throw std::invalid_argument("Proof gamut warning color is nonfinite");
  auto compiled = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + kSource).c_str()));
  if (!compiled.effect)
    throw std::runtime_error(std::string("Proof transform SkSL failed: ") + compiled.errorText.c_str());
  effect_ = std::move(compiled.effect);
  // Atlas: x = r + b * size, y = g; texel index (b * size + g) * size + r.
  const int width = static_cast<int>(size * size), height = static_cast<int>(size);
  std::vector<float> texels(std::size_t(width) * height * 4);
  for (std::size_t b = 0; b < size; ++b)
    for (std::size_t g = 0; g < size; ++g)
      for (std::size_t r = 0; r < size; ++r) {
        const auto& value = lut->texels[(b * size + g) * size + r];
        const std::size_t at = (g * width + r + b * size) * 4;
        for (std::size_t c = 0; c < 4; ++c) texels[at + c] = value[c];
      }
  const auto source_info = SkImageInfo::Make(width, height, kRGBA_F32_SkColorType, kUnpremul_SkAlphaType);
  const SkPixmap source(source_info, texels.data(), std::size_t(width) * 16);
  const auto info = source_info.makeColorType(kRGBA_F16_SkColorType);
  std::vector<std::uint16_t> halves(texels.size());
  if (!source.readPixels(info, halves.data(), std::size_t(width) * 8))
    throw std::runtime_error("Proof LUT conversion failed");
  lut_ = SkImages::RasterFromPixmapCopy(SkPixmap(info, halves.data(), std::size_t(width) * 8));
  if (!lut_) throw std::runtime_error("Proof LUT image failed");
}

sk_sp<SkShader> SkiaProofTransform::shader(sk_sp<SkShader> input) const {
  if (!input) throw std::invalid_argument("Proof presentation input is required");
  SkRuntimeEffectBuilder builder(effect_);
  builder.uniform("size") = static_cast<float>(color::ProofLut::kSize);
  builder.uniform("zeroNode") = static_cast<float>(color::ProofLut::kZeroNode);
  builder.uniform("stepsPerUnit") = color::ProofLut::kStepsPerUnit;
  builder.uniform("domainMin") = color::ProofLut::kDomainMin;
  builder.uniform("domainMax") = color::ProofLut::kDomainMax;
  const auto& w = presentation_.warning_color;
  builder.uniform("warning") = SkV4{w[0], w[1], w[2], presentation_.gamut_warning ? 1.0F : 0.0F};
  builder.uniform("proofColors") = presentation_.proof_colors ? 1.0F : 0.0F;
  builder.child("inputImage") = std::move(input);
  // Untagged: no Skia color conversion; this adapter owns the LUT semantics.
  builder.child("lut") = lut_->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
                                             SkSamplingOptions(SkFilterMode::kNearest));
  return builder.makeShader();
}
}  // namespace vecto::renderer
