#include "skia_dither_shared.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_working_color.hpp"
#include "skia_scratch_surface.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrRecordingContext.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace vecto::renderer::detail {
sk_sp<SkShader> dither_diffusion_shader(SkSurface& target,
    const core::EvaluatedEffect& effect, const DitherMapping& map,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  // Genuine dependency-carrying GPU diffusion. Pixels with t=x+2y are
  // independent. Four earlier wavefronts hold every Atkinson/FS predecessor;
  // five tiny textures rotate through those errors, with no image readbacks.
  auto* context = target.recordingContext();
  if (!context) { ++metrics.effect_surface_failures; return nullptr; }
  float min_x = std::numeric_limits<float>::max(), min_y = min_x;
  float max_x = -min_x, max_y = -min_x;
  for (const float x : {0.0F, float(input->width())})
    for (const float y : {0.0F, float(input->height())}) {
      const float gx = map.linear[0]*x+map.linear[2]*y+map.translation[0];
      const float gy = map.linear[1]*x+map.linear[3]*y+map.translation[1];
      min_x = std::min(min_x,gx); max_x = std::max(max_x,gx);
      min_y = std::min(min_y,gy); max_y = std::max(max_y,gy);
    }
  min_x = std::floor(min_x); min_y = std::floor(min_y);
  const double w = std::ceil(max_x)-min_x, h = std::ceil(max_y)-min_y;
  if (!std::isfinite(w+h) || w < 1 || h < 1 ||
      w > context->maxTextureSize() || h > context->maxTextureSize() || w*h > 16777216) {
    ++metrics.effect_surface_failures; return nullptr;
  }
  const int width = int(w), height = int(h);
  auto output = target.makeSurface(working_surface_info(width,height));
  std::array<sk_sp<SkSurface>,5> errors;
  // Error-row snapshots live only in this function's builder; only output's is returned.
  for (std::size_t row = 0; row < errors.size(); ++row)
    errors[row] = scratch_surface(*target.getCanvas(), working_surface_info(height,1),
                                  ScratchSurfaceSite::dither_error_first, row);
  if (!output || std::any_of(errors.begin(),errors.end(),[](const auto& row) { return !row; })) {
    ++metrics.effect_surface_failures; return nullptr;
  }
  output->getCanvas()->clear(SK_ColorTRANSPARENT);
  metrics.effect_surface_allocations += 6;
  for (auto& row : errors) row->getCanvas()->clear(SK_ColorTRANSPARENT);
  static const auto runtime = compile_dither((std::string(kLightAlphaSksl) + R"(
    uniform shader e1;
    uniform shader e2;
    uniform shader e3;
    uniform shader e4;
    uniform float4 inverseMap;
    uniform float2 inverseTranslation;
    uniform float2 origin;
    uniform int wave;
    uniform int width;
    uniform int atkinson;
    uniform int writeError;
    uniform float amount;
    uniform float diffusion;
    uniform float contrast;
    half4 main(float2 p) {
      float y = floor(p.x), x = float(wave)-2.0*y;
      if (x < 0.0 || x >= float(width)) return half4(0);
      float2 cell = float2(x,y) + origin + 0.5;
      float2 samplePoint = float2(inverseMap.x*cell.x+inverseMap.z*cell.y,
                                  inverseMap.y*cell.x+inverseMap.w*cell.y) + inverseTranslation;
      half4 original = inputImage.eval(samplePoint);
      float w = lightWeight(float4(original));
      if (w <= 0.0) return half4(0);
      float3 error = float3(0);
      if (atkinson != 0) {
        if (x > 0.0) error += float3(e1.eval(float2(y+0.5,0.5)).rgb);
        if (x > 1.0) error += float3(e2.eval(float2(y+0.5,0.5)).rgb);
        if (x > 0.0) error += float3(e3.eval(float2(y-0.5,0.5)).rgb);
        error += float3(e2.eval(float2(y-0.5,0.5)).rgb);
        if (x+1.0 < float(width)) error += float3(e1.eval(float2(y-0.5,0.5)).rgb);
        error += float3(e4.eval(float2(y-1.5,0.5)).rgb);
        error *= 0.125;
      } else {
        if (x > 0.0) error += float3(e1.eval(float2(y+0.5,0.5)).rgb)*7.0;
        if (x > 0.0) error += float3(e3.eval(float2(y-0.5,0.5)).rgb);
        error += float3(e2.eval(float2(y-0.5,0.5)).rgb)*5.0;
        if (x+1.0 < float(width)) error += float3(e1.eval(float2(y-0.5,0.5)).rgb)*3.0;
        error *= diffusion/16.0;
      }
      float3 c = tone(half4(original.rgb, half(w)));
      if (atkinson != 0) c = clamp((c-0.5)*contrast+0.5, 0.0, 1.0);
      c += error*amount;
      float3 q = quantize(c);
      if (writeError != 0) return half4(half3(clamp(c-q,-1.0,1.0)),1);
      return outputColor(q,1.0);
    }
  )").c_str());
  if (!runtime) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  bind_dither_colors(builder,effect);
  builder.uniform("inverseMap").set(map.inverse.data(),4);
  builder.uniform("inverseTranslation").set(map.inverse_translation.data(),2);
  const std::array<float,2> origin{min_x,min_y};
  builder.uniform("origin").set(origin.data(),2);
  builder.uniform("width") = width;
  builder.uniform("atkinson") = effect.dither.method == core::DitherMethod::atkinson ? 1 : 0;
  builder.uniform("amount") = float(effect.dither.amount);
  builder.uniform("diffusion") = float(effect.dither.diffusion);
  builder.uniform("contrast") = float(effect.dither.contrast);
  builder.child("inputImage") = input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{});
  constexpr std::array<const char*,4> names{"e1","e2","e3","e4"};
  for (int wave = 0; wave <= width-1+2*(height-1); ++wave) {
    builder.uniform("wave") = wave;
    for (int lag = 1; lag <= 4; ++lag) {
      auto previous = errors[std::size_t((wave-lag+5)%5)]->makeImageSnapshot();
      builder.child(names[std::size_t(lag-1)]) = previous->makeShader(
          SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{});
    }
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc);
    builder.uniform("writeError") = 1; paint.setShader(builder.makeShader());
    errors[std::size_t(wave%5)]->getCanvas()->drawRect(SkRect::MakeWH(float(height),1),paint);
    builder.uniform("writeError") = 0; paint.setShader(builder.makeShader());
    auto* canvas = output->getCanvas();
    canvas->save();
    // A one-pixel-wide diagonal, without AA: exactly the centres on x+2y=t.
    canvas->concat(SkMatrix::MakeAll(-2,1,float(wave+1), 1,0,0, 0,0,1));
    canvas->drawRect(SkRect::MakeWH(float(height),1),paint);
    canvas->restore();
    metrics.draw_calls += 2;
  }
  static const auto composite = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + R"(
    uniform shader inputImage;
    uniform shader quantized;
    uniform float4 mapping;
    uniform float2 translation;
    half4 main(float2 p) {
      half4 original = inputImage.eval(p);
      float w = lightWeight(float4(original));
      if (w <= 0.0) return original;
      float2 cell = float2(mapping.x*p.x+mapping.z*p.y,mapping.y*p.x+mapping.w*p.y)+translation;
      half4 q = quantized.eval(floor(cell)+0.5);
      // Zero-alpha light takes the quantized color at its weight and keeps alpha 0.
      half4 result = q*half(w);
      return half4(result.rgb, original.a > 0.0 ? result.a : original.a);
    }
  )").c_str())).effect;
  if (!composite) return nullptr;
  SkRuntimeEffectBuilder finish(composite);
  finish.uniform("mapping").set(map.linear.data(),4);
  const std::array<float,2> translation{map.translation[0]-min_x,map.translation[1]-min_y};
  finish.uniform("translation").set(translation.data(),2);
  finish.child("inputImage") = input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{});
  finish.child("quantized") = output->makeImageSnapshot()->makeShader(
      SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{});
  return finish.makeShader();
}
}
