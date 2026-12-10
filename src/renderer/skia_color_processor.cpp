#include "skia_color_processor.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include <cmath>
#include <regex>
#include <stdexcept>

namespace vecto::renderer {
SkiaColorProcessor::SkiaColorProcessor(const color::Processor& processor) {
  // This is a translation of OCIO's extracted resource-free gamma function,
  // not a GLSL compiler. The constructor cannot receive a custom config.
  auto source = processor.gpu_shader();
  source = std::regex_replace(source, std::regex("\\bvec4\\b"), "float4");
  source = std::regex_replace(source, std::regex("\\bvec3\\b"), "float3");
  source = std::regex_replace(source, std::regex("\\bgreaterThan\\b"), "vecto_greater");
  source = std::string(kLightAlphaSksl) + R"(
    float4 vecto_greater(float4 a, float4 b) {
      return float4(a.x > b.x ? 1 : 0, a.y > b.y ? 1 : 0,
                    a.z > b.z ? 1 : 0, a.w > b.w ? 1 : 0);
    }
  )" + source + R"(
    uniform shader inputImage;
    uniform float exposureScale;
    half4 main(float2 p) {
      float4 pixel = float4(inputImage.eval(p));
      float w = lightWeight(pixel);
      if (w <= 0) return half4(pixel);
      float4 straight = float4(pixel.rgb / w * exposureScale, 1);
      return half4(vecto_ocio(straight).rgb * w, pixel.a);
    }
  )";
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!compiled.effect)
    throw std::runtime_error(std::string("OCIO SkSL adaptation failed: ") + compiled.errorText.c_str());
  effect_ = std::move(compiled.effect);
}
sk_sp<SkShader> SkiaColorProcessor::shader(const sk_sp<SkImage>& input, float exposure) const {
  if (!input) throw std::invalid_argument("Invalid color presentation input or exposure");
  // Untagged F16 surfaces: this adapter alone owns the nonlinear conversion.
  return shader(input->makeRawShader(
      SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kNearest)), exposure);
}
sk_sp<SkShader> SkiaColorProcessor::shader(sk_sp<SkShader> input, float exposure) const {
  if (!input || !std::isfinite(exposure) || exposure < -20 || exposure > 20)
    throw std::invalid_argument("Invalid color presentation input or exposure");
  SkRuntimeEffectBuilder builder(effect_);
  builder.uniform("exposureScale") = std::exp2(exposure);
  builder.child("inputImage") = std::move(input);
  return builder.makeShader();
}
}  // namespace vecto::renderer
