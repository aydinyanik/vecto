#include "skia_color_adjustments.hpp"
#include "skia_blend_color_sksl.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"
#include <cstdio>

namespace vecto::renderer::detail {
namespace {
sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result=SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr,"Color adjustment shader: %s\n",result.errorText.c_str());
  return std::move(result.effect);
}
sk_sp<SkShader> replacement(const core::EvaluatedEffect& effect,core::Rect bounds,double scale,
    const sk_sp<SkImage>& input) {
  static const auto runtime=compile(kLightAlphaSksl+blend_color_sksl(core::BlendColorSpace::oklab)+R"(
    uniform shader image; uniform shader tolerance; uniform shader softness;
    uniform float3 sourceColor; uniform float3 targetColor; uniform int preserveShading;
    half4 main(float2 p) {
      float4 source=float4(image.eval(p));
      float w=lightWeight(source);
      if (w<=0 || sourceColor==targetColor) return half4(source);
      float3 c=source.rgb/w;
      float3 lab=blendToCoordinates(c), from=blendToCoordinates(sourceColor), to=blendToCoordinates(targetColor);
      float distance=length(lab-from), threshold=clamp(float(tolerance.eval(p).r),0,1);
      float feather=clamp(float(softness.eval(p).r),0,1);
      // RGB and alpha were rounded independently at the input F16 surface.
      // Match that storage precision in premultiplied space, even at zero tolerance.
      float3 error=abs(source.rgb-sourceColor*w);
      float3 rounding=max(abs(sourceColor*w)*.001,float3(0.00000006));
      bool exact=error.r<=rounding.r && error.g<=rounding.g && error.b<=rounding.b;
      float weight=exact || distance<=threshold ? 1.0 :
          (feather>0 ? 1.0-smoothstep(threshold,threshold+feather,distance) : 0.0);
      if (weight<=0) return half4(source);
      float3 adjusted=preserveShading!=0 ? blendFromCoordinates(lab+to-from) : targetColor;
      float3 rgb=mix(c,adjusted,weight)*w;
      return half4(clamp(rgb,float3(-65504),float3(65504)),source.a);
    }
  )");
  if (!runtime) return nullptr;
  const auto& settings=effect.color_replace;
  auto tolerance=effect_parameter(effect,"color_replace.tolerance",settings.tolerance,bounds,scale);
  auto softness=effect_parameter(effect,"color_replace.softness",settings.softness,bounds,scale);
  if (!tolerance || !softness) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image")=input->makeShader(SkSamplingOptions{});
  builder.child("tolerance")=std::move(tolerance); builder.child("softness")=std::move(softness);
  const auto from=working_color(settings.source_color), to=working_color(settings.target_color);
  builder.uniform("sourceColor")=SkV3{from.fR,from.fG,from.fB};
  builder.uniform("targetColor")=SkV3{to.fR,to.fG,to.fB};
  builder.uniform("preserveShading")=settings.preserve_shading?1:0;
  return builder.makeShader();
}
sk_sp<SkShader> overlay(const core::EvaluatedEffect& effect,core::Rect bounds,double scale,
    const sk_sp<SkImage>& input) {
  static const auto runtime=compile(std::string(kLightAlphaSksl)+R"(
    uniform shader image; uniform shader amount; uniform float3 overlayColor;
    half4 main(float2 p) {
      float4 source=float4(image.eval(p));
      float w=lightWeight(source);
      if (w<=0) return half4(source);
      float weight=clamp(float(amount.eval(p).r),0,1);
      float3 rgb=mix(source.rgb,overlayColor*w,weight);
      return half4(clamp(rgb,float3(-65504),float3(65504)),source.a);
    }
  )");
  if (!runtime) return nullptr;
  auto amount=effect_parameter(effect,"adjustment_mix",effect.adjustment_mix,bounds,scale);
  if (!amount) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image")=input->makeShader(SkSamplingOptions{});
  builder.child("amount")=std::move(amount);
  // Mix and swatch alpha never change the input coverage.
  const auto color=working_color(effect.overlay_color);
  builder.uniform("overlayColor")=SkV3{color.fR,color.fG,color.fB};
  return builder.makeShader();
}
sk_sp<SkShader> balance(const core::EvaluatedEffect& effect,core::Rect bounds,double scale,
    const sk_sp<SkImage>& input) {
  // Bradford cone response in linear sRGB. Relative log gains give symmetric
  // warm/cool and green/magenta controls. Normalize the transformed D65 neutral
  // to its original luminance so balance does not double as an exposure slider.
  static const auto runtime=compile(std::string(kLightAlphaSksl)+R"(
    uniform shader image; uniform shader temperature; uniform shader tint;
    float3 toLms(float3 c) {
      return float3(dot(c,float3(.4227253,.4913453,.0273579)),
          dot(c,float3(.0556998,.9615341,.0231838)),
          dot(c,float3(.0213826,.0876419,.9805081)));
    }
    float3 toRgb(float3 c) {
      return float3(dot(c,float3(2.5380444,-1.2932775,-.0402369)),
          dot(c,float3(-.1460039,1.1166486,-.0223240)),
          dot(c,float3(-.0422887,-.0716113,1.0226979)));
    }
    half4 main(float2 p) {
      float4 source=float4(image.eval(p));
      float w=lightWeight(source);
      if (w<=0) return half4(source);
      float temp=clamp(float(temperature.eval(p).r),-1,1), shift=clamp(float(tint.eval(p).r),-1,1);
      if (temp==0 && shift==0) return half4(source);
      float3 gains=exp2(float3(.5*temp+.25*shift,-.25*shift,-.5*temp+.25*shift));
      float3 white=toRgb(toLms(float3(1))*gains);
      float luminance=dot(white,float3(.2126,.7152,.0722));
      float3 rgb=toRgb(toLms(source.rgb/w)*gains)/luminance;
      return half4(clamp(rgb*w,float3(-65504),float3(65504)),source.a);
    }
  )");
  if (!runtime) return nullptr;
  auto temperature=effect_parameter(effect,"temperature_tint.temperature",effect.temperature_tint.temperature,bounds,scale);
  auto tint=effect_parameter(effect,"temperature_tint.tint",effect.temperature_tint.tint,bounds,scale);
  if (!temperature || !tint) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image")=input->makeShader(SkSamplingOptions{});
  builder.child("temperature")=std::move(temperature); builder.child("tint")=std::move(tint);
  return builder.makeShader();
}
}
sk_sp<SkShader> color_adjustment_shader(const core::EvaluatedEffect& effect,core::Rect bounds,double raster_scale,
    const sk_sp<SkImage>& input) {
  if (!input) return nullptr;
  return effect.type==core::EffectType::color_replace ? replacement(effect,bounds,raster_scale,input) :
      effect.type==core::EffectType::color_overlay ? overlay(effect,bounds,raster_scale,input) :
      effect.type==core::EffectType::temperature_tint ? balance(effect,bounds,raster_scale,input) : nullptr;
}
} // namespace vecto::renderer::detail
