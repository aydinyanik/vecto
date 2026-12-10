#include "skia_dither_shared.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace vecto::renderer::detail {
namespace {
#include "skia_blue_noise.inc"
}
sk_sp<SkShader> dither_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double raster, core::AffineTransform world,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics, core::EvaluationQuality quality) {
  if (!input) return nullptr;
  auto mapping = dither_mapping(effect, bounds, raster, world);
  if (effect.type == core::EffectType::dither &&
      (effect.dither.method == core::DitherMethod::atkinson ||
       effect.dither.method == core::DitherMethod::floyd_steinberg)) {
    if (quality == core::EvaluationQuality::interactive) {
      // True diffusion has ordered dependencies. Bound their submission cost
      // while dragging; preview/final retain the complete authored grid.
      const auto& m = mapping.linear;
      const double width = std::abs(m[0])*input->width()+std::abs(m[2])*input->height();
      const double height = std::abs(m[1])*input->width()+std::abs(m[3])*input->height();
      double coarsen = 1;
      while ((width+2*height)/coarsen > 508) coarsen *= 2;
      for (auto& value : mapping.linear) value /= float(coarsen);
      for (auto& value : mapping.translation) value /= float(coarsen);
      for (auto& value : mapping.inverse) value *= float(coarsen);
    }
    return dither_diffusion_shader(target, effect, mapping, input, metrics);
  }
  static const auto runtime = compile_dither((std::string(kLightAlphaSksl) + R"(
    uniform shader blueNoise;
    uniform float4 mapping;
    uniform float2 translation;
    uniform int method;
    uniform int matrixSize;
    uniform int pattern;
    uniform int invertPattern;
    uniform float2 seedParts;
    uniform float2 blueShift;
    uniform int frame;
    uniform float amount;
    float random(float2 cell) {
      float3 p = fract(float3(cell.x,cell.y,cell.x)*float3(0.1031,0.1030,0.0973)
          + float3(seedParts.x,seedParts.y,float(frame))*0.00137);
      p += dot(p,p.yzx+33.33);
      return fract((p.x+p.y)*p.z);
    }
    float bayer(float2 p) {
      float2 bits = mod(p,float(matrixSize));
      float rank = 0.0, divisor = 1.0;
      for (int i = 0; i < 3; ++i) {
        if (divisor >= float(matrixSize)) break;
        float2 bit = mod(floor(bits/divisor),2.0);
        rank = rank*4.0+mod(bit.x+bit.y,2.0)*2.0+bit.y;
        divisor *= 2.0;
      }
      return (float(rank) + 0.5) / float(matrixSize*matrixSize);
    }
    // Zero-alpha light is dithered at its weight and keeps alpha 0.
    half4 lightOutput(half4 color, half alpha) { return half4(color.rgb, alpha > 0.0 ? color.a : alpha); }
    half4 main(float2 p) {
      half4 original = inputImage.eval(p);
      float w = lightWeight(float4(original));
      if (w <= 0.0) return original;
      float3 c = tone(half4(original.rgb, half(w)));
      if (method == 6) return lightOutput(outputColor(quantize(c),w),original.a);
      float2 cell = floor(float2(mapping.x*p.x+mapping.z*p.y,
                                mapping.y*p.x+mapping.w*p.y) + translation);
      float threshold = 0.5;
      if (method == 0) threshold = bayer(cell);
      else if (method == 3) {
        float2 shift = blueShift + float2(float(frame*13), float(frame*7));
        threshold = (float(blueNoise.eval(cell + shift + 0.5).a)*255.0 + 0.5)/256.0;
      } else if (method == 4) threshold = random(cell);
      else if (method == 5) {
        float2 q = mod(cell, 8.0);
        if (pattern == 0) threshold = mod(cell.x+cell.y, 2.0)*0.5+0.25;
        else if (pattern == 1) threshold = (mod(q.x+q.y,8.0)+0.5)/8.0;
        else if (pattern == 2) threshold = (min(mod(q.x+q.y,8.0),mod(q.x-q.y,8.0))+0.5)/4.0;
        else if (pattern == 3) threshold = clamp(length(q-3.5)/5.0, 0.01, 0.99);
        else if (pattern == 4) threshold = (q.y+0.5)/8.0;
        else threshold = (max(abs(q.x-3.5),abs(q.y-3.5))+0.5)/4.0;
      }
      if (invertPattern != 0) threshold = 1.0 - threshold;
      return lightOutput(outputColor(ordered(c,threshold,amount),w),original.a);
    }
  )").c_str());
  if (!runtime) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  bind_dither_colors(builder, effect);
  builder.uniform("mapping").set(mapping.linear.data(), 4);
  builder.uniform("translation").set(mapping.translation.data(), 2);
  const auto& d = effect.dither;
  builder.uniform("method") = effect.type == core::EffectType::color_palette ? 6 : int(d.method);
  builder.uniform("matrixSize") = 2 << int(d.matrix);
  builder.uniform("pattern") = int(d.pattern);
  builder.uniform("invertPattern") = d.invert && (d.method == core::DitherMethod::bayer ||
      d.method == core::DitherMethod::custom_pattern) ? 1 : 0;
  const std::array<float,2> seed_parts{float(d.seed & 65535),float(d.seed >> 16)};
  builder.uniform("seedParts").set(seed_parts.data(),2);
  auto hash = std::uint32_t(d.seed)*0x9e3779b9U; hash ^= hash >> 16; hash *= 0x7feb352dU; hash ^= hash >> 15;
  const std::array<float,2> blue_shift{float(hash & 31U),float((hash >> 5) & 31U)};
  builder.uniform("blueShift").set(blue_shift.data(),2);
  builder.uniform("frame") = int(std::fmod(effect.dither_frame, 1048576.0));
  builder.uniform("amount") = float(d.amount);
  builder.child("inputImage") = input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{});
  builder.child("blueNoise") = blue_noise_image()->makeShader(SkTileMode::kRepeat,SkTileMode::kRepeat,SkSamplingOptions{});
  return builder.makeShader();
}
}
