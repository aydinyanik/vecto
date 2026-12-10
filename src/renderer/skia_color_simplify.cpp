#include "skia_color_simplify.hpp"
#include "skia_refinement_yield.hpp"
#include "skia_playback_cache.hpp"
#include "skia_adapter_conversions.hpp"
#include "color_simplify_compute.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_optical_flow.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
// The compute adapters write top-left rows. makeSurface inherits the caller's
// origin, which may be bottom-left even on Vulkan; request this origin explicitly.
sk_sp<SkSurface> compute_surface(SkSurface& target,int width,int height) {
  return SkSurfaces::RenderTarget(target.recordingContext(),skgpu::Budgeted::kYes,
      working_info(width,height),0,kTopLeft_GrSurfaceOrigin,nullptr);
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image,float scale=1) {
  if (!image) return nullptr;
  const auto matrix=SkMatrix::Scale(scale,scale);
  return image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kLinear),&matrix);
}
sk_sp<SkImage> render(SkSurface& target,const sk_sp<SkShader>& shader,int width,int height,SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  auto surface=target.makeSurface(working_surface_info(width,height));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  // A Final refinement draws the pass in bands that yield to input (skia_refinement_yield.hpp).
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader);
  draw_paint_in_bands(*surface->getCanvas(), paint, width, height, "color_simplify.pass"); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
sk_sp<SkRuntimeEffect> runtime() {
  static const auto program=[] {
    auto result=SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl)+R"(
      uniform shader image; uniform shader lattice; uniform shader radius; uniform shader tolerance; uniform shader protection;
      uniform shader previous; uniform shader previousModes; uniform shader flow; uniform shader residual;
      uniform float2 extent; uniform float2 weights;
      uniform int taps; uniform int iterations; uniform int history;
      uniform float stability; uniform float flowScale;
      float3 lab(float3 c) {
        float3 lms=float3(dot(c,float3(.4122214708,.5363325363,.0514459929)),
          dot(c,float3(.2119034982,.6806995451,.1073969566)),dot(c,float3(.0883024619,.2817188376,.6299787005)));
        lms=sign(lms)*pow(abs(lms),float3(1.0/3.0));
        return float3(dot(lms,float3(.2104542553,.7936177850,-.0040720468))*weights.x,
          dot(lms,float3(1.9779984951,-2.4285922050,.4505937099))*weights.y,
          dot(lms,float3(.0259040371,.7827717662,-.8086757660))*weights.y);
      }
      // Zero-alpha light takes part by its light weight.
      float3 signal(float4 c) { return lab(lightStraight(c,1e-8)); }
      float4 main(float2 p) {
        float4 original=float4(image.eval(p));
        float r=max(0,radius.eval(p).r), threshold=max(0,tolerance.eval(p).r);
        float ow=lightWeight(original,1e-8);
        if (r<.001 || ow<=1e-8) return original;
        float3 center=signal(original), mode=original.rgb/ow;
        float edge=0;
        for (int a=0;a<4;++a) {
          float2 d=a==0 ? float2(1,0) : a==1 ? float2(-1,0) : a==2 ? float2(0,1) : float2(0,-1);
          float4 v=float4(image.eval(p+d));
          if (lightWeight(v,1e-8)>1e-8) edge=max(edge,length(signal(v)-center));
        }
        threshold*=1-clamp(protection.eval(p).r,0,1)*.9*clamp(edge/max(threshold,1e-6),0,1);
        if (history!=0 && residual.eval(float2(.5)).r<.08) {
          float2 back=float2(flow.eval(p*flowScale).ba)/flowScale, q=p+back;
          float2 forward=float2(flow.eval(q*flowScale).rg)/flowScale;
          float4 old=float4(previous.eval(q)), prior=float4(previousModes.eval(q));
          float error=length(signal(old)-center);
          if (all(greaterThanEqual(q,float2(.5))) && all(lessThanEqual(q,extent-.5)) &&
              length(back+forward)<1.5 && abs(lightWeight(old,1e-8)-ow)<.1 && lightWeight(prior,1e-8)>1e-8 && error<max(threshold*1.5,.005))
            mode=mix(mode,lightStraight(prior,1e-8),stability*.5*(1-smoothstep(0,max(threshold*1.5,.005),error)));
        }
        float2 position=p;
        for (int iteration=0;iteration<8;++iteration) {
          if (iteration>=iterations) break;
          float3 key=lab(mode), sum=float3(0); float total=0; float2 location=float2(0);
          for (int y=-4;y<=4;++y) for (int x=-4;x<=4;++x) {
            if (x < -taps || x > taps || y < -taps || y > taps) continue;
            float2 delta=float2(x,y)/float(taps);
            if (dot(delta,delta)>1) continue;
            float2 q=position+delta*r;
            if (any(lessThan(q,float2(.5))) || any(greaterThan(q,extent-.5))) continue;
            float4 sample=float4(lattice.eval(q));
            float3 difference=signal(sample)-key;
            float sw=lightWeight(sample,1e-8);
            if (sw<=1e-8 || dot(difference,difference)>threshold*threshold+1e-12) continue;
            float weight=exp(-2*dot(delta,delta));
            sum+=sample.rgb*weight; total+=sw*weight; location+=q*sw*weight;
          }
          if (total<=1e-8) break;
          float3 next=sum/total; float2 nextPosition=location/total;
          bool converged=length(nextPosition-position)<.15 && length(lab(next)-key)<.0005;
          mode=next; position=nextPosition;
          if (converged) break;
        }
        return float4(mode*ow,original.a);
      }
    )").c_str()));
    if (!result.effect) std::fprintf(stderr,"Color Simplify: %s\n",result.errorText.c_str());
    return std::move(result.effect);
  }();
  return program;
}
int smooth_taps(core::EvaluationQuality quality) {
  return quality==core::EvaluationQuality::interactive ? 2 : quality==core::EvaluationQuality::final ? 4 : 3;
}
// Smooth samples at most a 9x9 lattice spread over its radius. Lattice samples
// sparser than ~1.5 px alias into a regular grid, so they read a copy low-passed
// to about half their spacing. Each pixel's own color and edge test stay at full
// resolution, so it still converges to the mode on its own side of an edge.
sk_sp<SkImage> lattice_source(SkSurface& target,const sk_sp<SkImage>& image,double radius_pixels,
    core::EvaluationQuality quality,SceneDrawMetrics& metrics) {
  const double spacing=radius_pixels/smooth_taps(quality);
  if (!image || spacing<=1.5) return image;
  auto surface=target.makeSurface(working_surface_info(image->width(),image->height()));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  const auto sigma=float(spacing*.5);
  if (!refinement_yield("color_simplify.lattice")) return surface->makeImageSnapshot();
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc);
  paint.setImageFilter(SkImageFilters::Blur(sigma,sigma,SkTileMode::kClamp,nullptr));
  surface->getCanvas()->drawImage(image,0,0,SkSamplingOptions(),&paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
sk_sp<SkImage> smooth(SkSurface& target,const core::EvaluatedEffect& effect,core::Rect bounds,double scale,
    core::EvaluationQuality quality,const sk_sp<SkImage>& input,const sk_sp<SkImage>& previous,
    const sk_sp<SkImage>& modes,const std::optional<FlowField>& flow,SceneDrawMetrics& metrics) {
  const auto program=runtime(); if (!program) return nullptr;
  SkRuntimeShaderBuilder builder(program);
  const auto& s=effect.color_simplify;
  builder.child("image")=raw(input);
  const auto lattice=lattice_source(target,input,s.radius*scale,quality,metrics);
  if (!lattice) return nullptr;
  builder.child("lattice")=raw(lattice);
  builder.child("radius")=effect_parameter(effect,"color_simplify.radius",s.radius,bounds,scale,scale);
  builder.child("tolerance")=effect_parameter(effect,"color_simplify.color_tolerance",s.color_tolerance,bounds,scale);
  builder.child("protection")=effect_parameter(effect,"color_simplify.edge_protection",s.edge_protection,bounds,scale);
  builder.child("previous")=raw(previous ? previous : input); builder.child("previousModes")=raw(modes ? modes : input);
  builder.child("flow")=raw(flow ? flow->flow : input); builder.child("residual")=raw(flow ? flow->residual : input);
  builder.uniform("extent")=SkV2{float(input->width()),float(input->height())};
  builder.uniform("weights")=SkV2{float(s.lightness),float(s.chroma)};
  builder.uniform("history")=flow && previous && modes ? 1 : 0;
  builder.uniform("flowScale")=flow ? flow->scale : 1.f; builder.uniform("stability")=float(s.temporal_stability);
  builder.uniform("taps")=smooth_taps(quality);
  builder.uniform("iterations")=quality==core::EvaluationQuality::interactive ? 3 : quality==core::EvaluationQuality::final ? 8 : 5;
  return render(target,builder.makeShader(),input->width(),input->height(),metrics);
}
}
sk_sp<SkShader> color_simplify_shader(SkSurface& target,const core::EvaluatedEffect& effect,core::Rect bounds,
    double scale,core::EvaluationQuality quality,const sk_sp<SkImage>& input,SceneDrawMetrics& metrics) {
  if (!input) return nullptr;
  // Exact at the incoming FX raster: no working-resolution budget, so neither this
  // effect nor anything upstream of it is resampled while editing.
  const int width=input->width(),height=input->height();
  const auto& current=input;
  sk_sp<SkImage> previous,modes;
  std::optional<FlowField> flow;
  if (effect.color_simplify.temporal_stability>0 && !effect.temporal_samples.empty() && effect.temporal_samples.front().source.item) {
    auto surface=target.makeSurface(working_surface_info(width,height));
    if (!surface) return nullptr;
    ++metrics.effect_surface_allocations;
    const auto& sample=effect.temporal_samples.front().source;
    auto& canvas=*surface->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
    canvas.scale(float(scale),float(scale)); canvas.translate(float(-bounds.x),float(-bounds.y));
    canvas.concat(sk_matrix(sample.to_owner));
    // A source of another time is not part of this frame: never retain it in the playback cache.
    const PlaybackRenderSuspend other_time;
    if (!draw_live_effect_item(canvas,*sample.item,quality,metrics,true)) return nullptr;
    previous=surface->makeImageSnapshot();
    // Fixed independently evaluated history makes seeking and playback agree.
    modes=smooth(target,effect,bounds,scale,quality,previous,{},{},{},metrics);
    FlowSettings settings; settings.max_width=512;
    flow=dis_flow_estimator().estimate(*target.getCanvas(),previous,current,settings,metrics);
  }
  auto filtered=smooth(target,effect,bounds,scale,quality,current,previous,modes,flow,metrics);
  if (!filtered) return nullptr;
  if (effect.color_simplify.mode==core::ColorSimplifyMode::regions ||
      effect.color_simplify.output!=core::ColorSimplifyOutput::filled) {
    if (!refinement_yield("color_simplify.regions")) return raw(filtered);
    auto surface=compute_surface(target,width,height);
    if (!surface) return nullptr;
    ++metrics.effect_surface_allocations;
    const auto dispatch=color_simplify_dispatch(width,height,scale,effect.color_simplify);
    if (!color_simplify_compute(*surface,filtered,dispatch)) return nullptr;
    metrics.draw_calls+=color_simplify_phases(dispatch).size();
    filtered=surface->makeImageSnapshot();
  }
  return raw(filtered);
}
}
