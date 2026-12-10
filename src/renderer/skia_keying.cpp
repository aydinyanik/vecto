#include "skia_keying.hpp"
#include "skia_light_spread.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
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
#include <mutex>
#include <string>

namespace vecto::renderer::detail {
namespace {
sk_sp<SkSurface> surface(SkSurface& target,SceneDrawMetrics& metrics,bool matte=false) {
  // Scalar mattes live in half-float alpha: a quarter of the working RGBA memory.
  const auto alpha=SkImageInfo::Make(target.width(),target.height(),kA16_float_SkColorType,kPremul_SkAlphaType);
  auto result=matte?target.makeSurface(alpha):nullptr;
  const std::size_t pixel_bytes=result?2:working_surface_bytes_per_pixel();
  if (!result) result=target.makeSurface(working_surface_info(target.width(),target.height()));
  if (!result) {++metrics.effect_surface_failures;return {};}
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,
      std::size_t(target.width())*std::size_t(target.height())*pixel_bytes);
  result->getCanvas()->clear(SK_ColorTRANSPARENT);return result;
}
sk_sp<SkShader> pixels(double value) {
  static const auto runtime=keying_runtime("uniform float value; float4 main(float2 p) {return float4(value,0,0,1);}");
  if (!runtime) return {};
  SkRuntimeEffectBuilder b(runtime);b.uniform("value")=float(value);return b.makeShader();
}
// Small radii use one direct disc pass; larger radii use the shared logarithmic
// extrema pyramid. Crossovers measured at 4K: one pyramid query beats the disc
// above 10 px, and the band's two queries plus difference above 13 px.
constexpr int kDirectMorph=10, kDirectBand=13;
enum class Morph {dilate,erode,band};
// Same circular footprint and one-pixel fractional fringe as light spread.
sk_sp<SkImage> disc(SkSurface& target,const sk_sp<SkImage>& input,double radius,Morph mode,SceneDrawMetrics& metrics) {
  const int extent=std::clamp(int(std::ceil(radius)),1,kDirectBand);
  static std::array<std::once_flag,kDirectBand> compiled;
  static std::array<sk_sp<SkRuntimeEffect>,kDirectBand> variants;
  std::call_once(compiled[std::size_t(extent-1)],[&] {
    variants[std::size_t(extent-1)]=keying_runtime("const int K="+std::to_string(extent)+";"+R"(
      uniform shader matte; uniform float radius; uniform int mode;
      half4 main(float2 p) {
        float grown=0, shrunk=1;
        for (int y=-K;y<=K;++y) for (int x=-K;x<=K;++x) {
          float fringe=length(float2(x,y))-radius;
          if (fringe>=1) continue;
          fringe=max(fringe,0);float a=float(matte.eval(p+float2(x,y)).a);
          grown=max(grown,a-fringe);shrunk=min(shrunk,a+fringe);
        }
        float v=mode==0?grown:mode==1?shrunk:grown-shrunk;return half4(clamp(v,0,1));
      }
    )");
  });
  const auto& runtime=variants[std::size_t(extent-1)];
  if (!runtime) {++metrics.effect_surface_failures;return {};}
  SkRuntimeEffectBuilder b(runtime);
  b.child("matte")=input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kNearest));
  b.uniform("radius")=float(radius);b.uniform("mode")=int(mode);
  return keying_matte(target,b.makeShader(),metrics);
}
sk_sp<SkImage> morph(SkSurface& target,const sk_sp<SkImage>& input,double radius,bool erode,SceneDrawMetrics& metrics) {
  if (radius<=kDirectMorph) return disc(target,input,radius,erode?Morph::erode:Morph::dilate,metrics);
  const auto shader=pixels(radius);if (!shader) return {};
  return spread_light_alpha(target,input,shader,erode,metrics);
}
}
sk_sp<SkRuntimeEffect> keying_runtime(const std::string& code) {
  auto result=SkRuntimeEffect::MakeForShader(SkString(code.c_str()));
  if (!result.effect) std::fprintf(stderr,"Keying shader: %s\n",result.errorText.c_str());
  return std::move(result.effect);
}
sk_sp<SkShader> keying_image(const sk_sp<SkImage>& image) {
  return image?image->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear)):SkShaders::Color(SK_ColorTRANSPARENT);
}
sk_sp<SkImage> keying_matte(SkSurface& target,sk_sp<SkShader> shader,SceneDrawMetrics& metrics) {
  if (!shader) return {};
  auto output=surface(target,metrics,true);if (!output) return {};
  SkPaint paint;paint.setShader(std::move(shader));paint.setBlendMode(SkBlendMode::kSrc);
  output->getCanvas()->drawPaint(paint);return output->makeImageSnapshot();
}
sk_sp<SkImage> keying_filter(SkSurface& target,const sk_sp<SkImage>& input,double blur,double grow,SceneDrawMetrics& metrics) {
  if (!input || (blur<=0 && grow==0)) return input;
  auto image=input;
  if (grow!=0) {
    image=morph(target,image,std::abs(grow),grow<0,metrics);
    if (!image || blur<=0) return image;
  }
  const bool matte=grow!=0 || input->colorType()==kA16_float_SkColorType;
  auto output=surface(target,metrics,matte);
  if (!output) return {};
  SkPaint paint;paint.setImageFilter(SkImageFilters::Blur(float(blur*.5),float(blur*.5),SkTileMode::kDecal,nullptr));
  output->getCanvas()->drawImage(image,0,0,SkSamplingOptions{},&paint);
  return output->makeImageSnapshot();
}
sk_sp<SkImage> keying_source(SkSurface& target,const std::shared_ptr<const core::EvaluatedScene>& scene,
    core::Rect bounds,double scale,core::AffineTransform owner_world,SceneDrawMetrics& metrics) {
  if (!scene) return {};
  const auto inverse=core::inverse(owner_world);if (!inverse) return {};
  auto output=surface(target,metrics);if (!output) return {};
  auto& canvas=*output->getCanvas();
  canvas.scale(float(scale),float(scale));canvas.translate(float(-bounds.x),float(-bounds.y));
  canvas.concat(sk_matrix(*inverse));
  core::CanvasProjection projection;projection.scale=1;projection.device_scale=1;
  const auto source=draw_evaluated_scene(canvas,*scene,target.width(),target.height(),{},target.width(),target.height(),1,
      nullptr,nullptr,nullptr,false,&projection);
  metrics.gpu_readbacks += source.gpu_readbacks;
  accumulate_quality_failures(metrics, source);
  metrics.effect_surface_allocations+=source.effect_surface_allocations;metrics.effect_stages+=source.effect_stages;
  metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,source.largest_effect_surface_bytes);
  return output->makeImageSnapshot();
}
sk_sp<SkImage> keying_band(SkSurface& target,const sk_sp<SkImage>& matte,double radius,SceneDrawMetrics& metrics) {
  if (!matte || radius<=0) return {};
  if (radius<=kDirectBand) return disc(target,matte,radius,Morph::band,metrics);
  const auto inner=morph(target,matte,radius,true,metrics), outer=morph(target,matte,radius,false,metrics);
  if (!inner || !outer) return {};
  static const auto runtime=keying_runtime(
      "uniform shader inner; uniform shader outer; half4 main(float2 p) {return half4(outer.eval(p).a-inner.eval(p).a);}");
  if (!runtime) return {};
  SkRuntimeEffectBuilder b(runtime);b.child("inner")=keying_image(inner);b.child("outer")=keying_image(outer);
  return keying_matte(target,b.makeShader(),metrics);
}
std::string keying_color_sksl() {
  return R"(
    float3 keyerStraight(float4 c) {return c.a>0?c.rgb/c.a:float3(0);}
    float keyerLuma(float3 c) {return dot(c,float3(.2126,.7152,.0722));}
    float3 keyerRanges(float value,float lo,float hi,float soft) {
      float low=min(lo,hi), high=max(lo,hi), halfWidth=max(soft*.5,.0001);
      float shadow=1-smoothstep(low-halfWidth,low+halfWidth,value);
      float highlight=smoothstep(high-halfWidth,high+halfWidth,value);
      float3 weights=float3(shadow,max(0,1-shadow-highlight),highlight);
      return weights/max(dot(weights,float3(1)),.0001);
    }
    float keyerDifference(float3 c,int channel,float balance) {
      float a=channel==0?c.g:c.r, b=channel==2?c.g:c.b;
      float screen=channel==0?c.r:channel==1?c.g:c.b;
      return screen-mix(min(a,b),max(a,b),balance);
    }
    float3 keyerChroma(float3 c) {
      c=max(c,float3(0));return c/max(max(c.r,max(c.g,c.b)),.0001);
    }
  )";
}
} // namespace vecto::renderer::detail
