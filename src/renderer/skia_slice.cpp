#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
#include "skia_color_adjustment_math.inc"
sk_sp<SkRuntimeEffect> runtime() {
  static const auto effect=[] {
    const auto source=std::string(kLightAlphaSksl)+kColorAdjustmentMath+R"(
      uniform shader image; uniform shader regions; uniform shader parameters;
      uniform float2 origin; uniform float2 frame; uniform float2 boundsOrigin;
      uniform float raster; uniform float maskScale; uniform int edge; uniform int hideOpenAreas;
      uniform float strength; uniform int singleRegion;
      float3 hsv(float3 c, float hue, float saturation, float value) {
        float hi=max(c.r,max(c.g,c.b)), lo=min(c.r,min(c.g,c.b)), delta=hi-lo;
        float h=0, s=hi>0?delta/hi:0;
        if(delta>0) h=(hi==c.r?(c.g-c.b)/delta:hi==c.g?(c.b-c.r)/delta+2:(c.r-c.g)/delta+4)/6;
        h=fract(h+hue/360); s=clamp(s*saturation,0,1);
        float3 hueRgb=clamp(abs(fract(h+float3(0,2.0/3,1.0/3))*6-3)-1,0,1);
        return mix(float3(1),hueRgb,s)*clamp(hi*value,0,1);
      }
      half4 sample_slice(float2 p) {
        float id=float(singleRegion);
        if(singleRegion==0) {
          float4 region=regions.eval(p*maskScale);
          id=floor(region.r*255+.5)+floor(region.g*255+.5)*256;
        }
        if(id<.5) return image.eval(p)*half(hideOpenAreas!=0?1-strength:1);
        float4 m=parameters.eval(float2(.5,id-.5));
        float4 t=parameters.eval(float2(1.5,id-.5));
        float4 color=parameters.eval(float2(2.5,id-.5));
        float2 local=boundsOrigin+p/raster;
        float2 q=(float2(m.x*local.x+m.y*local.y,m.z*local.x+m.w*local.y)+t.xy-boundsOrigin)*raster;
        // Preserve exact neutral sampling, including antialiased source edges.
        if(edge!=4 && (abs(q.x-p.x)>.0001 || abs(q.y-p.y)>.0001)) {
          float2 v=q-origin;
          if(edge==0) v=frame-abs(mod(v,frame*2)-frame);
          else if(edge==1) v=mod(v,frame);
          else if(edge==3 && (v.x<0 || v.y<0 || v.x>=frame.x || v.y>=frame.y)) return half4(0);
          if(edge!=3) v=clamp(v,min(float2(.5),frame*.5),max(frame-.5,frame*.5));
          q=origin+v;
        }
        float4 result=image.eval(q);
        float w=lightWeight(result);
        if(w<=0) return half4(result*t.z);
        if(abs(t.w)>.00001 || abs(color.x-1)>.00001 || abs(color.y-1)>.00001) {
          float3 rgb=clamp(result.rgb/w,0,1);
          rgb=hsv(float3(encode(rgb.r),encode(rgb.g),encode(rgb.b)),t.w,color.x,color.y);
          result.rgb=float3(decode(rgb.r),decode(rgb.g),decode(rgb.b))*w;
        }
        return half4(result*t.z);
      }
      half4 main(float2 p) {
        // Free Pieces supersamples coverage, not source shading: keep input
        // sampling at the output pixel center to avoid blurring it on resolve.
        if(singleRegion!=0) return sample_slice(floor(p)+float2(.5));
        if(maskScale<1.5) return sample_slice(p);
        float2 a=regions.eval((p+float2(-.25,-.25))*maskScale).rg;
        float2 b=regions.eval((p+float2(.25,-.25))*maskScale).rg;
        float2 c=regions.eval((p+float2(-.25,.25))*maskScale).rg;
        float2 d=regions.eval((p+float2(.25,.25))*maskScale).rg;
        if(a==b && a==c && a==d) return sample_slice(p);
        // Average transformed colors, never region IDs. This gives shared edges
        // complete coverage without cracks, including translucent input.
        return (sample_slice(p+float2(-.25,-.25))+sample_slice(p+float2(.25,-.25))+
                sample_slice(p+float2(-.25,.25))+sample_slice(p+float2(.25,.25)))*.25;
      }
    )";
    auto compiled=SkRuntimeEffect::MakeForShader(SkString(source));
    if (!compiled.effect) std::fprintf(stderr,"Slice shader: %s\n",compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  return effect;
}
} // namespace

sk_sp<SkShader> slice_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  const auto& slices=effect.slices;
  if (!input || source.empty() || !slices.regions || slices.samples.empty() || effect.slice.strength<=0) return {};
  const bool free_pieces=effect.slice.edge==core::SliceEdge::free_pieces;
  const bool hide_open_areas=effect.slice.mode==core::SliceMode::custom && effect.slice.hide_open_areas;
  // A neutral content transform still needs the Custom Curves mask when gaps
  // are hidden. Grid/Voronoi retain their exact neutral pass-through.
  if (!hide_open_areas && std::ranges::all_of(slices.samples,[](const auto& sample) {return sample==core::SliceSample{};})) return {};
  const auto program=runtime(); if (!program) {++metrics.effect_surface_failures; return {};}
  // Bounded local GPU-only ID raster (at most 4096² RGBA8). The compact F32
  // parameter table is uploaded; no source-image pixels ever visit the CPU.
  const int aa=quality!=core::EvaluationQuality::interactive && input->width()<=2048 && input->height()<=2048?2:1;
  const int width=input->width()*aa,height=input->height()*aa;
  sk_sp<SkSurface> mask;
  if (!free_pieces) {
    mask=target.makeSurface(SkImageInfo::Make(width,height,kRGBA_8888_SkColorType,kPremul_SkAlphaType));
    if (!mask) {++metrics.effect_surface_failures; return {};}
    ++metrics.effect_surface_allocations;
    metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,std::size_t(width)*height*4);
    auto* canvas=mask->getCanvas(); canvas->clear(SK_ColorBLACK);
    canvas->scale(float(scale*aa),float(scale*aa)); canvas->translate(float(-bounds.x),float(-bounds.y));
  }
  std::vector<SkColor4f> data; data.reserve(slices.samples.size()*3);
  for (std::size_t i=0;i<slices.samples.size();++i) {
    const auto& region=(*slices.regions)[i]; const auto& sample=slices.samples[i]; const auto& m=sample.transform;
    const auto id=std::uint32_t(i+1);
    if (mask) {
      SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setAntiAlias(false);
      paint.setColor4f({float(id&255u)/255,float((id>>8)&255u)/255,0,1});
      const std::shared_ptr<const core::CanonicalPath> path(slices.regions,&region.boundary);
      mask->getCanvas()->drawPath(cached_sk_path(path,metrics),paint); ++metrics.draw_calls;
    }
    data.push_back({float(m.a),float(m.c),float(m.b),float(m.d)});
    data.push_back({float(m.tx),float(m.ty),float(sample.opacity),float(sample.hue)});
    data.push_back({float(sample.saturation),float(sample.value),0,1});
  }
  const auto table=working_raster_image(SkPixmap(SkImageInfo::Make(3,int(slices.samples.size()),kRGBA_F32_SkColorType,kPremul_SkAlphaType),data.data(),3*sizeof(SkColor4f)));
  const auto ids=mask?mask->makeImageSnapshot():nullptr;
  if (!table || (mask && !ids)) {++metrics.effect_surface_failures; return {};}
  SkRuntimeEffectBuilder builder(program);
  builder.uniform("origin")=SkV2{float((source.x-bounds.x)*scale),float((source.y-bounds.y)*scale)};
  builder.uniform("frame")=SkV2{float(source.width*scale),float(source.height*scale)};
  builder.uniform("boundsOrigin")=SkV2{float(bounds.x),float(bounds.y)};
  builder.uniform("raster")=float(scale); builder.uniform("maskScale")=float(aa);
  builder.uniform("edge")=int(effect.slice.edge);
  builder.uniform("hideOpenAreas")=int(hide_open_areas);
  builder.uniform("strength")=float(effect.slice.strength);builder.uniform("singleRegion")=0;
  builder.child("image")=input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("regions")=ids?ids->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{}):SkShaders::Color(SK_ColorTRANSPARENT);
  builder.child("parameters")=table->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
  if (!free_pieces) return builder.makeShader();
  // Free pieces are composited individually, so transparent/partly opaque pieces
  // reveal those underneath instead of an ID mask discarding the lower layers.
  // Rasterize shared subpixel coverage without per-piece antialiasing, then
  // resolve once after source-over. Separate AA edges otherwise leave a seam
  // where touching pieces each cover only part of the same output pixel.
  auto output=target.makeSurface(working_surface_info(width,height));
  if (!output) {++metrics.effect_surface_failures;return {};}
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,
      std::size_t(width)*height*working_surface_bytes_per_pixel());
  auto* canvas=output->getCanvas();canvas->clear(SK_ColorTRANSPARENT);
  canvas->scale(float(aa),float(aa));
  if (effect.slice.mode==core::SliceMode::custom && (!hide_open_areas || effect.slice.strength<1)) {
    canvas->save();canvas->scale(float(scale),float(scale));canvas->translate(float(-bounds.x),float(-bounds.y));
    for (const auto& region:*slices.regions) {
      const std::shared_ptr<const core::CanonicalPath> path(slices.regions,&region.boundary);
      canvas->clipPath(cached_sk_path(path,metrics),SkClipOp::kDifference,false);
    }
    canvas->setMatrix(SkMatrix::Scale(float(aa),float(aa)));
    SkPaint remainder;remainder.setAlphaf(hide_open_areas?float(1-effect.slice.strength):1);
    canvas->drawImage(input,0,0,SkSamplingOptions{},&remainder);++metrics.draw_calls;canvas->restore();
  }
  for (std::size_t i=0;i<slices.samples.size();++i) {
    const auto& transform=slices.samples[i].window_transform;
    const auto matrix=SkMatrix::MakeAll(float(scale*transform.a),float(scale*transform.c),float(scale*(transform.tx-bounds.x)),
        float(scale*transform.b),float(scale*transform.d),float(scale*(transform.ty-bounds.y)),0,0,1);
    const std::shared_ptr<const core::CanonicalPath> path(slices.regions,&(*slices.regions)[i].boundary);
    const auto moved=cached_sk_path(path,metrics).makeTransform(matrix);
    builder.uniform("singleRegion")=int(i+1);
    SkPaint paint;paint.setAntiAlias(false);paint.setShader(builder.makeShader());
    canvas->drawPath(moved,paint);++metrics.draw_calls;
  }
  const auto result=output->makeImageSnapshot();
  const auto resolve=SkMatrix::Scale(1.f/aa,1.f/aa);
  return result?result->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear),&resolve):nullptr;
}
} // namespace vecto::renderer::detail
