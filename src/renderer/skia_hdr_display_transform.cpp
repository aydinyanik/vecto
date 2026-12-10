#include "skia_hdr_display_transform.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "include/core/SkShader.h"
#include <cmath>
#include <stdexcept>
#include <string>

namespace vecto::renderer {
SkiaHdrDisplayTransform::SkiaHdrDisplayTransform() {
  // Mirrors hdr_shoulder() on max(R,G,B). Negative components carry colors outside
  // the sRGB gamut through scRGB; they are bounded at one reference white.
  auto compiled = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + R"(
    uniform shader inputImage;
    uniform float exposureScale;
    uniform float reference;
    uniform float knee;
    uniform float peak;
    half4 main(float2 p) {
      float4 pixel = float4(inputImage.eval(p));
      float w = lightWeight(pixel);
      if (w <= 0) return half4(pixel);
      float3 color = max(pixel.rgb / w * (exposureScale * reference), float3(-reference));
      float top = max(max(color.r, color.g), color.b);
      if (top > knee) {
        float over = top - knee;
        float room = peak - knee;
        color *= (knee + room * over / (over + room)) / top;
      }
      return half4(color * w, pixel.a);
    }
  )").c_str()));
  if (!compiled.effect)
    throw std::runtime_error(std::string("HDR presentation shader failed: ") + compiled.errorText.c_str());
  effect_ = std::move(compiled.effect);
}

sk_sp<SkShader> SkiaHdrDisplayTransform::shader(sk_sp<SkShader> input, float exposure,
                                                const HdrDisplayMapping& mapping) const {
  if (!input || !std::isfinite(exposure) || exposure < -20 || exposure > 20 ||
      !(mapping.reference > 0) || !(mapping.knee > 0) || !(mapping.peak > mapping.knee))
    throw std::invalid_argument("Invalid HDR presentation input");
  SkRuntimeEffectBuilder builder(effect_);
  builder.uniform("exposureScale") = std::exp2(exposure);
  builder.uniform("reference") = mapping.reference;
  builder.uniform("knee") = mapping.knee;
  builder.uniform("peak") = mapping.peak;
  builder.child("inputImage") = std::move(input);
  return builder.makeShader();
}
}  // namespace vecto::renderer
