#include "skia_delta_keyer.hpp"
#include "skia_keyer_finish.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <string_view>

namespace vecto::renderer::detail {
namespace {
void color(SkRuntimeEffectBuilder& b,const char* name,core::Color value) {
  const auto c=working_color(value);b.uniform(name)=SkV3{c.fR,c.fG,c.fB};
}
sk_sp<SkShader> raw_key(const core::EvaluatedEffect& effect,core::Rect bounds,double scale,
    int channel,const sk_sp<SkImage>& image,const sk_sp<SkImage>& plate) {
  static const auto runtime=keying_runtime(keying_color_sksl()+R"(
    uniform shader image; uniform shader plate; uniform shader gain; uniform shader balance;
    uniform float3 screenColor; uniform float3 reference; uniform float3 tuning;
    uniform int channel; uniform float plateMix; uniform float low; uniform float high; uniform float softness;
    half4 main(float2 p) {
      float4 source=float4(image.eval(p));if (source.a<=0) return half4(0);
      float3 c=keyerStraight(source);float4 clean=float4(plate.eval(p));
      float3 bg=mix(screenColor,keyerStraight(clean),plateMix*clamp(clean.a,0,1));
      float3 neutral=max(reference,float3(.001));
      float b=clamp(float(balance.eval(p).r),0,1), denominator=keyerDifference(bg/neutral,channel,b);
      // A neutral/black sample contains no usable screen chroma: preserve input.
      float screen=denominator>.00001?max(0,keyerDifference(c/neutral,channel,b))/denominator:0;
      float strength=max(0,float(gain.eval(p).r))*dot(keyerRanges(keyerLuma(c),low,high,softness),tuning);
      float alpha=clamp(1-screen*strength,0,1);return half4(alpha);
    }
  )");
  if (!runtime) return {};
  const auto& s=effect.delta_keyer;SkRuntimeEffectBuilder b(runtime);
  b.child("image")=keying_image(image);b.child("plate")=keying_image(plate);
  b.child("gain")=effect_parameter(effect,"delta_keyer.gain",s.gain,bounds,scale);
  b.child("balance")=effect_parameter(effect,"delta_keyer.balance",s.balance,bounds,scale);
  color(b,"screenColor",s.screen_color);color(b,"reference",s.key_reference);
  b.uniform("channel")=channel;b.uniform("plateMix")=float(s.clean_plate_mix);
  b.uniform("tuning")=SkV3{float(s.key_shadows),float(s.key_midtones),float(s.key_highlights)};
  b.uniform("low")=float(s.range_low);b.uniform("high")=float(s.range_high);b.uniform("softness")=float(s.range_softness);
  return b.makeShader();
}
sk_sp<SkShader> pre_key(const core::DeltaKeyerSettings& s,const sk_sp<SkImage>& image,const sk_sp<SkImage>& plate) {
  static const auto runtime=keying_runtime(keying_color_sksl()+R"(
    uniform shader image; uniform shader plate; uniform float3 screenColor;
    uniform float threshold; uniform float softness; uniform float plateMix;
    half4 main(float2 p) {
      float4 src=float4(image.eval(p)), clean=float4(plate.eval(p));
      if (src.a<=0) return half4(0);
      float3 bg=mix(screenColor,keyerStraight(clean),plateMix*clamp(clean.a,0,1));
      float distance=length(keyerChroma(keyerStraight(src))-keyerChroma(bg));
      float a=softness>0?smoothstep(threshold,threshold+softness,distance):float(distance>threshold);
      return half4(a);
    }
  )");
  if (!runtime) return {};SkRuntimeEffectBuilder b(runtime);
  b.child("image")=keying_image(image);b.child("plate")=keying_image(plate);color(b,"screenColor",s.screen_color);
  b.uniform("threshold")=float(s.pre_threshold);b.uniform("softness")=float(s.pre_softness);
  b.uniform("plateMix")=float(s.clean_plate_mix);return b.makeShader();
}
sk_sp<SkShader> matte_levels(const core::EvaluatedEffect& effect,core::Rect bounds,double scale,
    const sk_sp<SkImage>& raw,const sk_sp<SkImage>& pre) {
  static const auto runtime=keying_runtime(R"(
    uniform shader raw; uniform shader pre; uniform shader black; uniform shader white; uniform shader gamma;
    uniform int usePre;
    half4 main(float2 p) {
      float a=float(raw.eval(p).a);if (usePre!=0) a=min(a,float(pre.eval(p).a));
      float lo=clamp(float(black.eval(p).r),0,1),hi=clamp(float(white.eval(p).r),0,1);
      a=hi>lo?clamp((a-lo)/(hi-lo),0,1):float(a>lo);
      a=pow(a,1/max(.01,float(gamma.eval(p).r)));return half4(a);
    }
  )");
  if (!runtime) return {};const auto& s=effect.delta_keyer;SkRuntimeEffectBuilder b(runtime);
  b.child("raw")=keying_image(raw);b.child("pre")=keying_image(pre);b.uniform("usePre")=int(s.pre_matte);
  b.child("black")=effect_parameter(effect,"delta_keyer.black_clip",s.black_clip,bounds,scale);
  b.child("white")=effect_parameter(effect,"delta_keyer.white_clip",s.white_clip,bounds,scale);
  b.child("gamma")=effect_parameter(effect,"delta_keyer.matte_gamma",s.matte_gamma,bounds,scale);
  return b.makeShader();
}
}
sk_sp<SkShader> delta_keyer_shader(SkSurface& target,const core::EvaluatedEffect& effect,core::Rect bounds,
    double scale,core::AffineTransform world,const sk_sp<SkImage>& input,SceneDrawMetrics& metrics,const sk_sp<SkImage>& analysis,
    GraphSideImages graph_sides) {
  if (!input) return {};const auto& s=effect.delta_keyer;
  const auto screen=working_color(s.screen_color);
  const int channel=s.screen==core::KeyerScreen::green?1:s.screen==core::KeyerScreen::blue?2:
      s.screen==core::KeyerScreen::red?0:screen.fG>=screen.fR && screen.fG>=screen.fB?1:screen.fB>=screen.fR?2:0;
  KeyerImages images;images.input=input;
  // A source wired in an FX Graph already lies in this raster; its picker's scene is not captured.
  const auto source=[&](std::string_view property,const std::shared_ptr<const core::EvaluatedScene>& scene) {
    const auto wired=graph_side_image(effect,graph_sides,property);
    return wired.wired ? wired.image : keying_source(target,scene,bounds,scale,world,metrics);
  };
  images.plate=source("delta_keyer.clean_plate",effect.keyer_plate_scene);
  if (effect.keyer_plate_scene && !images.plate) return {};
  auto blurred=keying_filter(target,analysis ? analysis : input,s.pre_blur*scale,0,metrics);if (!blurred) return {};
  images.raw=keying_matte(target,raw_key(effect,bounds,scale,channel,blurred,images.plate),metrics);
  if (!images.raw) return {};
  if (s.pre_matte || s.view==core::KeyerView::pre_matte) {
    images.pre=keying_matte(target,pre_key(s,blurred,images.plate),metrics);
    images.pre=keying_filter(target,images.pre,s.pre_blur_radius*scale,s.pre_erode*scale,metrics);
    if (!images.pre) return {};
  }
  blurred.reset();
  const auto mapped=[&](std::string_view property) {
    return std::ranges::any_of(effect.parameter_maps,[&](const auto& map) {return map.property==property;});
  };
  // Identity levels reuse the raw matte instead of rendering a copy.
  if (s.pre_matte || s.black_clip!=0 || s.white_clip!=1 || s.matte_gamma!=1 || mapped("delta_keyer.black_clip") ||
      mapped("delta_keyer.white_clip") || mapped("delta_keyer.matte_gamma"))
    images.matte=keying_matte(target,matte_levels(effect,bounds,scale,images.raw,images.pre),metrics);
  else images.matte=images.raw;
  if (!images.matte) return {};
  if (s.view!=core::KeyerView::pre_matte) images.pre.reset();
  // Opening removes background speckles; closing fills foreground pinholes.
  for (const auto amount:{-s.clean_background,s.clean_foreground}) if (amount!=0) {
    images.matte=keying_filter(target,images.matte,0,amount*4*scale,metrics);
    images.matte=keying_filter(target,images.matte,0,-amount*4*scale,metrics);
    if (!images.matte) return {};
  }
  images.matte=keying_filter(target,images.matte,s.matte_blur*scale,s.erode_dilate*scale,metrics);
  if (!images.matte) return {};
  images.band=keying_band(target,images.matte,s.fringe_size*scale,metrics);
  images.solid=source("delta_keyer.solid_source",effect.keyer_solid_scene);
  images.garbage=source("delta_keyer.garbage_source",effect.keyer_garbage_scene);
  if ((s.fringe_size>0 && !images.band) || (effect.keyer_solid_scene && !images.solid) ||
      (effect.keyer_garbage_scene && !images.garbage)) return {};
  return keyer_finish(effect,bounds,scale,channel,images);
}
} // namespace vecto::renderer::detail
