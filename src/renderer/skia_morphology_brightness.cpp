#include "skia_morphology_brightness.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
sk_sp<SkRuntimeEffect> program(const char* source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!result.effect) std::fprintf(stderr, "Morphology brightness shader: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kNearest));
}
}

bool compensate_morphology_brightness(SkSurface& output, const sk_sp<SkImage>& input,
    const core::EvaluatedEffect& effect, core::Rect bounds, double scale, SceneDrawMetrics& metrics) {
  if (effect.morphology.alpha_only) return true;
  bool mapped = false;
  for (const auto& map : effect.parameter_maps)
    if (map.property == "morphology.brightness_response") { mapped = true; break; }
  if (!mapped && effect.morphology.brightness_response == 100) return true;
  // Zero-alpha light counts and is corrected by its light weight.
  static const auto reduction = program((std::string(kLightAlphaSksl) + R"(
    uniform shader source; uniform shader result; uniform shader previous;
    uniform int first;
    float4 sampleAt(float2 p) {
      if (first == 0) return previous.eval(p);
      float4 a = source.eval(p), b = result.eval(p);
      return float4(dot(a.rgb,float3(.2126,.7152,.0722)),lightWeight(a),
                    dot(b.rgb,float3(.2126,.7152,.0722)),lightWeight(b))*1024;
    }
    half4 main(float2 p) {
      float2 q = floor(p)*2 + .5;
      return half4((sampleAt(q)+sampleAt(q+float2(1,0))+
                    sampleAt(q+float2(0,1))+sampleAt(q+float2(1,1)))*.25);
    }
  )").c_str());
  static const auto correction = program((std::string(kLightAlphaSksl) + R"(
    uniform shader result; uniform shader statistics; uniform shader response;
    half4 main(float2 p) {
      float4 c = result.eval(p), sums = statistics.eval(float2(.5));
      float w = lightWeight(c);
      if (w <= 0 || sums.y <= 0 || sums.w <= 0) return half4(c);
      float before = sums.x/sums.y, after = sums.z/sums.w;
      float amount = 1-clamp(response.eval(p).r,-100,100)*.01;
      float target = max(0,after+amount*(before-after));
      float3 rgb = after > 0 ? c.rgb*(target/after) : float3(target*w);
      // Premultiplied HDR color may exceed its weight; only the lower bound applies.
      return half4(max(rgb,float3(0)),c.a);
    }
  )").c_str());
  if (!input || !reduction || !correction) return false;
  auto result = output.makeImageSnapshot();
  if (!result) return false;
  const auto source_shader = raw(input), result_shader = raw(result);
  if (!source_shader || !result_shader) return false;
  sk_sp<SkImage> statistics;
  int width = input->width(), height = input->height();
  do {
    width = (width+1)/2; height = (height+1)/2;
    // Data, not color. Scale weights before averaging to retain sparse coverage
    // in the renderable F16 format used by the production working surfaces.
    auto level = output.makeSurface(SkImageInfo::Make(width,height,kRGBA_F16_SkColorType,kPremul_SkAlphaType));
    if (!level) return false;
    ++metrics.effect_surface_allocations;
    metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
        std::size_t(width)*std::size_t(height)*8);
    SkRuntimeEffectBuilder builder(reduction);
    builder.child("source") = source_shader; builder.child("result") = result_shader;
    builder.child("previous") = statistics ? raw(statistics) : source_shader;
    builder.uniform("first") = int(!statistics);
    SkPaint paint; paint.setShader(builder.makeShader()); paint.setBlendMode(SkBlendMode::kSrc);
    if (!paint.getShader()) return false;
    level->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
    ++metrics.draw_calls;
    statistics = level->makeImageSnapshot();
    if (!statistics) return false;
  } while (width > 1 || height > 1);
  SkRuntimeEffectBuilder builder(correction);
  builder.child("result") = result_shader; builder.child("statistics") = raw(statistics);
  const auto response = effect_parameter(effect, "morphology.brightness_response",
      effect.morphology.brightness_response, bounds, scale);
  if (!response) return false;
  builder.child("response") = response;
  SkPaint paint; paint.setShader(builder.makeShader()); paint.setBlendMode(SkBlendMode::kSrc);
  if (!paint.getShader()) return false;
  output.getCanvas()->drawRect(SkRect::MakeWH(float(output.width()),float(output.height())),paint);
  ++metrics.draw_calls;
  return true;
}
}
