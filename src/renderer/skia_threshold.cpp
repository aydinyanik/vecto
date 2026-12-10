#include "skia_threshold.hpp"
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
#include <string>
namespace vecto::renderer::detail {
sk_sp<SkShader> threshold_shader(const core::EvaluatedEffect& effect, core::Rect bounds,
    double raster_scale, const sk_sp<SkImage>& input) {
  static const auto runtime = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + R"(
      uniform shader image; uniform shader cutoff; uniform shader upper;
      uniform shader softness; uniform shader split;
      uniform int inputMode; uniform int mode; uniform int outputMode;
      uniform int rgbOutput; uniform int channelOrder;
      uniform float4 lowColor; uniform float4 highColor;
      float encode(float c) {
        c=clamp(c,0,1); return c<=.0031308?12.92*c:1.055*pow(c,1.0/2.4)-.055;
      }
      float compare(float v,float t,float w) {
        return w>0?smoothstep(t-w*.5,t+w*.5,v):step(t,v);
      }
      float mask(float v,float low,float high,float w) {
        if(mode==0) return compare(v,low,w);
        if(mode==1) return 1-compare(v,low,w);
        float lo=min(low,high),hi=max(low,high);
        float inside=compare(v,lo,w)*(1-compare(v,hi,w));
        return mode==2?inside:1-inside;
      }
      half4 main(float2 p) {
        float4 source=float4(image.eval(p));
        float coverage=lightWeight(source);
        if(coverage<=0) return half4(source);
        float3 straight=source.rgb/coverage;
        float3 c=float3(encode(straight.r),encode(straight.g),encode(straight.b));
        float t=clamp(float(cutoff.eval(p).r),0,1);
        float u=clamp(float(upper.eval(p).r),0,1);
        float w=clamp(float(softness.eval(p).r),0,1);
        if(inputMode==5 || inputMode==6) {
          // Luminance RGB Split starts from the same monochrome signal in all
          // channels. Only the cutoffs separate; source hue cannot tint zero split.
          if(inputMode==6) c=float3(encode(dot(straight,float3(.2126,.7152,.0722))));
          float s=clamp(float(split.eval(p).r),-1,1);
          float3 offsets=channelOrder==0?float3(-1,0,1):
              (channelOrder==1?float3(-1,1,0):float3(0,-1,1));
          // Do not clamp offset cutoffs: channels can become wholly rejected or
          // accepted at the extremes, instead of sticking at black/white edges.
          float3 lo=float3(t)+offsets*s,hi=float3(u)+offsets*s;
          float3 m=float3(mask(c.r,lo.r,hi.r,w),mask(c.g,lo.g,hi.g,w),mask(c.b,lo.b,hi.b,w));
          return half4((rgbOutput==0?m:straight*m)*coverage,source.a);
        }
        float v=inputMode==0?encode(dot(straight,float3(.2126,.7152,.0722))):
            (inputMode==1?source.a:(inputMode==2?c.r:(inputMode==3?c.g:c.b)));
        float m=mask(v,t,u,w);
        if(outputMode==1) return half4(float3(m)*coverage,source.a);
        if(outputMode==2) return half4(source*m);
        // Interpolate premultiplied authored colors; never invent coverage outside input.
        float4 lo=float4(lowColor.rgb*lowColor.a,lowColor.a);
        float4 hi=float4(highColor.rgb*highColor.a,highColor.a);
        float4 o=mix(lo,hi,m);
        return half4(o.rgb*coverage,o.a*source.a);
      }
    )").c_str()));
    if(!compiled.effect) std::fprintf(stderr,"Threshold shader: %s\n",compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if(!runtime||!input) return nullptr;
  const auto& s=effect.threshold;
  const auto parameter=[&](const char* id,double v){return effect_parameter(effect,id,v,bounds,raster_scale);};
  auto cutoff=parameter("threshold.threshold",s.threshold),upper=parameter("threshold.upper",s.upper);
  auto softness=parameter("threshold.softness",s.softness),split=parameter("threshold.rgb_split",s.rgb_split);
  if(!cutoff||!upper||!softness||!split) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image")=input->makeShader(SkSamplingOptions{});
  builder.child("cutoff")=std::move(cutoff);builder.child("upper")=std::move(upper);
  builder.child("softness")=std::move(softness);builder.child("split")=std::move(split);
  builder.uniform("inputMode")=int(s.input);builder.uniform("mode")=int(s.mode);
  builder.uniform("outputMode")=int(s.output);builder.uniform("rgbOutput")=int(s.rgb_output);
  builder.uniform("channelOrder")=int(s.order);
  const auto lo=working_color(s.low_color),hi=working_color(s.high_color);
  builder.uniform("lowColor")=SkV4{lo.fR,lo.fG,lo.fB,lo.fA};
  builder.uniform("highColor")=SkV4{hi.fR,hi.fG,hi.fB,hi.fA};
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
