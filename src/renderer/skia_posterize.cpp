#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw_internal.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
// Posterize quantizes unpremultiplied bounded encoded-sRGB per channel; alpha is
// kept. Level counts arrive as parameter shaders (constant without Fields), so the
// uniform and Field paths share one quantizer. Rounded counts give classic
// posterization; Smooth Levels keeps fractional counts, whose grid of 1/n steps
// always keeps black and white as levels.
sk_sp<SkShader> posterize_shader(const core::EvaluatedEffect& effect, const sk_sp<SkImage>& input,
    sk_sp<SkShader> red, sk_sp<SkShader> green, sk_sp<SkShader> blue) {
  static const auto runtime = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + R"(
      uniform shader image; uniform shader red; uniform shader green; uniform shader blue;
      uniform int smoothLevels;
      float encode(float c) {
        c = clamp(c, 0, 1);
        return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
      }
      float decode(float c) {
        c = clamp(c, 0, 1);
        return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
      }
      float steps(float levels) {
        float count = clamp(levels, 2, 256);
        return (smoothLevels != 0 ? count : floor(count + 0.5)) - 1;
      }
      float quantize(float c, float n) {
        c = encode(c);
        float q = min(floor(c * n + 0.5), floor(n)) / n;
        return decode(1.0 - c < c - q ? 1.0 : q);
      }
      half4 main(float2 p) {
        float4 source = float4(image.eval(p));
        float w = lightWeight(source);
        if (w <= 0) return half4(source);
        float3 c = source.rgb / w;
        float3 q = float3(quantize(c.r, steps(red.eval(p).r)), quantize(c.g, steps(green.eval(p).r)),
            quantize(c.b, steps(blue.eval(p).r)));
        return half4(q * w, source.a);
      }
    )").c_str()));
    if (!compiled.effect) std::fprintf(stderr, "Posterize shader: %s\n", compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime || !input || !red || !green || !blue) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = input->makeShader(SkSamplingOptions{});
  builder.child("red") = std::move(red);
  builder.child("green") = std::move(green);
  builder.child("blue") = std::move(blue);
  builder.uniform("smoothLevels") = effect.posterize.smooth ? 1 : 0;
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
