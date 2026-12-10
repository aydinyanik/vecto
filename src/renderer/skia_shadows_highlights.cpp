#include "skia_shadows_highlights.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_histogram.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

namespace vecto::renderer::detail {
namespace {
#include "skia_effect_blur_sampling.inc"
sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result=SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr,"Shadows / Highlights: %s\n",result.errorText.c_str());
  return std::move(result.effect);
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kLinear));
}
sk_sp<SkImage> render(SkSurface& target, int width, int height,
    const sk_sp<SkShader>& shader, SceneDrawMetrics& metrics) {
  if (!shader) return {};
  auto surface=target.makeSurface(working_surface_info(width,height));
  if (!surface) return {};
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,working_surface_info(width,height).computeMinByteSize());
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(shader);
  surface->getCanvas()->drawPaint(paint);++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
sk_sp<SkImage> gaussian(SkSurface& target,const sk_sp<SkImage>& input,double radius,SceneDrawMetrics& metrics) {
  if (radius<.001) return input;
  auto surface=target.makeSurface(working_surface_info(input->width(),input->height()));
  if (!surface) return {};
  ++metrics.effect_surface_allocations;
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);
  paint.setImageFilter(SkImageFilters::Blur(float(radius),float(radius),SkTileMode::kDecal,nullptr));
  surface->getCanvas()->clear(SK_ColorTRANSPARENT);
  surface->getCanvas()->drawImage(input,0,0,SkSamplingOptions{},&paint);++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
std::optional<double> uniform_radius(const core::EvaluatedEffect& effect,const char* property,double base) {
  for (const auto& map:effect.parameter_maps)
    if (map.property==property && (map.pixels || map.pass_program))
      return uniform_effect_parameter(effect,property);
  return base;
}
constexpr auto transfer=R"(
  float3 encodeTone(float3 v) {
    float3 a=abs(v);
    return sign(v)*mix(12.92*a,1.055*pow(a,float3(1.0/2.4))-.055,step(.0031308,a));
  }
  float3 decodeTone(float3 v) {
    float3 a=abs(v);
    return sign(v)*mix(a/12.92,pow((a+.055)/1.055,float3(2.4)),step(.04045,a));
  }
)";
// A GPU inverse CDF lets Fields choose a different clipping percentile per pixel.
// Two rows retain precision near either tail (the useful clip range is 0..49%).
sk_sp<SkImage> quantiles(SkSurface& target,const sk_sp<SkImage>& input,SceneDrawMetrics& metrics) {
  application::HistogramRequest request;request.domain=application::HistogramDomain::luminosity;
  auto bins=histogram_surface(*target.getCanvas(),input,request,metrics);
  if (!bins) return {};
  static const auto runtime=compile(R"(
    uniform shader bins;
    float count(float i) {return bins.eval(float2(i+.5,.5)).r*64+bins.eval(float2(i+258.5,.5)).r;}
    float4 main(float2 p) {
      float total=0;int occupied=0;
      for(int i=0;i<256;++i) {float n=count(float(i));total+=n;if(n>0) occupied++;}
      if(total<=0 || occupied<2) return float4(p.y<1 ? 0 : 1,0,0,1);
      float t=pow(clamp((p.x-.5)/255,0,1),3)*.49;
      float target=(p.y<1 ? t : 1-t)*total,sum=0;
      for(int i=0;i<256;++i) {
        float n=count(float(i));
        if(n>0 && sum+n>=target) return float4((float(i)+clamp((target-sum)/n,0,1))/256,0,0,1);
        sum+=n;
      }
      return float4(1,0,0,1);
    }
  )");
  if (!runtime) return {};
  SkRuntimeEffectBuilder b(runtime);b.child("bins")=raw(bins->makeImageSnapshot());
  return render(target,256,2,b.makeShader(),metrics);
}
}
sk_sp<SkShader> shadows_highlights_shader(SkSurface& target,const core::EvaluatedEffect& effect,
    core::Rect bounds,double scale,core::EvaluationQuality quality,const sk_sp<SkImage>& input,SceneDrawMetrics& metrics) {
  if (!input) return {};
  static const auto encode=compile(std::string(kLightAlphaSksl)+transfer+R"(
    uniform shader source;
    half4 main(float2 p) {
      float4 c=float4(source.eval(p));
      // Zero-alpha light counts as neighborhood content at its weight.
      float w=lightWeight(c);
      float y=w>0 ? dot(encodeTone(c.rgb/w),float3(.2126,.7152,.0722)) : 0;
      return half4(float3(y*w),w);
    }
  )");
  static const auto local=compile(field_blur_sampling_source()+R"(
    uniform shader shadowRadius;uniform shader highlightRadius;uniform int taps;
    uniform shader shadowBlur;uniform shader highlightBlur;uniform int shadowUniform;uniform int highlightUniform;
    half4 main(float2 p) {
      float4 s=float4(shadowUniform!=0 ? shadowBlur.eval(p) : variable_gaussian(p,max(0,shadowRadius.eval(p).r),taps));
      float4 h=float4(highlightUniform!=0 ? highlightBlur.eval(p) : variable_gaussian(p,max(0,highlightRadius.eval(p).r),taps));
      return half4(s.a>0 ? s.r/s.a : 0,h.a>0 ? h.r/h.a : 0,0,1);
    }
  )");
  static const auto correction=compile(std::string(kLightAlphaSksl)+transfer+R"(
    uniform shader source;uniform shader neighborhoods;uniform shader quantile;uniform shader mixAmount;
    uniform shader shadowAmount;uniform shader shadowWidth;uniform shader highlightAmount;uniform shader highlightWidth;
    uniform shader colorCorrection;uniform shader midtoneContrast;uniform shader blackClip;uniform shader whiteClip;
    float clipPoint(float amount,float row) {
      return quantile.eval(float2(pow(clamp(amount/.49,0,1),1.0/3.0)*255+.5,row)).r;
    }
    half4 main(float2 p) {
      float4 sourceColor=float4(source.eval(p));float w=lightWeight(sourceColor);if(w<=0) return half4(sourceColor);
      float amount=clamp(mixAmount.eval(p).r,0,1);if(amount<=0) return half4(sourceColor);
      float sa=clamp(shadowAmount.eval(p).r,-1,1),ha=clamp(highlightAmount.eval(p).r,-1,1);
      float contrast=clamp(midtoneContrast.eval(p).r,-1,1);
      float bc=clamp(blackClip.eval(p).r,0,.49),wc=clamp(whiteClip.eval(p).r,0,.49);
      if(sa==0 && ha==0 && contrast==0 && bc==0 && wc==0) return half4(sourceColor);
      float3 rgb=encodeTone(sourceColor.rgb/w);
      float y=dot(rgb,float3(.2126,.7152,.0722));float base=clamp(y,0,1);
      float2 neighborhood=clamp(float2(neighborhoods.eval(p).rg),0,1);
      float sw=clamp(shadowWidth.eval(p).r,0,1),hw=clamp(highlightWidth.eval(p).r,0,1);
      float s=sw>0 ? 1-smoothstep(0,sw,neighborhood.x) : 0;
      float h=hw>0 ? 1-smoothstep(0,hw,1-neighborhood.y) : 0;
      // Independent recovery gains, weighted by local tonal membership. Endpoints
      // are retained; no detail is invented in fully clipped black or white.
      float lift=sqrt(base)-base, deepen=base*base-base;
      float shadowChange=sa>=0 ? lift*sa : deepen*(-sa);
      float highlightChange=ha>=0 ? deepen*ha : lift*(-ha);
      float recovered=base+shadowChange*s+highlightChange*h;
      recovered+=contrast*(recovered-.5)*4*recovered*(1-recovered)*.5;
      float low=bc>0 ? clipPoint(bc,.5) : 0,high=wc>0 ? clipPoint(wc,1.5) : 1;
      if(high-low>1.0/256 && (bc>0 || wc>0)) recovered=clamp((recovered-low)/(high-low),0,1);
      float chroma=1+clamp(colorCorrection.eval(p).r,-1,1)*max(abs(sa)*s,abs(ha)*h);
      float3 adjusted=float3(y+recovered-base)+(rgb-y)*chroma;
      float3 result=decodeTone(adjusted)*w;
      return half4(mix(sourceColor.rgb,clamp(result,float3(-65504),float3(65504)),amount),sourceColor.a);
    }
  )");
  if (!encode || !local || !correction) return {};
  const auto& settings=effect.shadows_highlights;
  const auto parameter=[&](const char* name,double base,double multiplier=1) {
    return effect_parameter(effect,name,base,bounds,scale,multiplier);
  };
  SkRuntimeEffectBuilder e(encode);e.child("source")=input->makeShader(SkSamplingOptions{});
  const auto tones=render(target,input->width(),input->height(),e.makeShader(),metrics);
  if (!tones) return {};
  double maximum=std::max(settings.shadow_radius,settings.highlight_radius);
  for (const auto& map:effect.parameter_maps)
    if (map.property=="shadows_highlights.shadow_radius" || map.property=="shadows_highlights.highlight_radius")
      maximum=std::max({maximum,map.support,map.maximum});
  const int taps=quality==core::EvaluationQuality::interactive ? 8 : 16;
  const auto shadow=uniform_radius(effect,"shadows_highlights.shadow_radius",settings.shadow_radius);
  const auto highlight=uniform_radius(effect,"shadows_highlights.highlight_radius",settings.highlight_radius);
  auto pyramid=field_blur_pyramid(target,tones,(shadow && highlight ? 0 : maximum)*scale,taps,metrics);
  if (!pyramid) return {};
  SkRuntimeEffectBuilder l(local);pyramid->bind(l);l.uniform("taps")=taps;
  const auto shadow_blur=shadow ? gaussian(target,tones,*shadow*scale,metrics) : tones;
  const auto highlight_blur=shadow && highlight && *shadow==*highlight ? shadow_blur :
      highlight ? gaussian(target,tones,*highlight*scale,metrics) : tones;
  if (!shadow_blur || !highlight_blur) return {};
  l.child("shadowBlur")=raw(shadow_blur);l.child("highlightBlur")=raw(highlight_blur);
  l.uniform("shadowUniform")=int(shadow.has_value());l.uniform("highlightUniform")=int(highlight.has_value());
  auto sr=parameter("shadows_highlights.shadow_radius",settings.shadow_radius,scale);
  auto hr=parameter("shadows_highlights.highlight_radius",settings.highlight_radius,scale);
  if (!sr || !hr) return {};
  l.child("shadowRadius")=sr;l.child("highlightRadius")=hr;
  auto neighborhoods=render(target,input->width(),input->height(),l.makeShader(),metrics);
  if (!neighborhoods) return {};
  bool clipping=settings.black_clip>0 || settings.white_clip>0;
  for (const auto& map:effect.parameter_maps)
    clipping=clipping || map.property=="shadows_highlights.black_clip" || map.property=="shadows_highlights.white_clip";
  auto range=clipping ? quantiles(target,input,metrics) : sk_sp<SkImage>{};
  if (clipping && !range) return {};
  SkRuntimeEffectBuilder b(correction);
  b.child("source")=input->makeShader(SkSamplingOptions{});b.child("neighborhoods")=raw(neighborhoods);
  b.child("quantile")=range ? raw(range) : SkShaders::Color(SK_ColorBLACK);
  auto mix=parameter("adjustment_mix",effect.adjustment_mix);if (!mix) return {};
  b.child("mixAmount")=std::move(mix);
  constexpr std::array uniforms{"shadowAmount","shadowWidth","","highlightAmount","highlightWidth","", "colorCorrection","midtoneContrast","blackClip","whiteClip"};
  for (std::size_t i=0;i<uniforms.size();++i) {
    if (uniforms[i][0]=='\0') continue;
    const auto& f=core::shadows_highlights_fields[i];
    auto shader=parameter(f.property,settings.*f.member);if (!shader) return {};
    b.child(uniforms[i])=std::move(shader);
  }
  return b.makeShader();
}
} // namespace vecto::renderer::detail
