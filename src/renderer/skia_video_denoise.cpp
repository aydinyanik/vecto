#include "skia_video_denoise.hpp"
#include "skia_edge_smoothing.hpp"
#include "skia_flow_cache.hpp"
#include "skia_playback_cache.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace vecto::renderer::detail {
namespace {
// Fixed working-RGB YCoCg basis on sRGB-encoded values: video noise is close to
// uniform in encoded code values, so one noise model fits shadows and highlights.
// No range clipping or alpha filtering. All coordinates below are in the current
// effect raster.
// Rounds a stored value to the nearest half-float. GPUs may convert float to
// half toward zero (NVIDIA does); over the chained band passes that truncation
// darkened even a flat, noise-free frame by ~0.3%. A value that is already
// exactly representable is stored unchanged, so the passes stay unbiased.
// halfStore is 0 for full-precision (F32) surfaces, which need no rounding.
const std::string kExactHalf = R"(
uniform float halfStore;
float exactHalf(float v) {
  float a=abs(v);
  if(a<6.103515625e-05) return sign(v)*floor(a*16777216+.5)/16777216;
  if(a>=65504) return sign(v)*65504;
  float e=floor(log2(a));
  if(exp2(e)>a) e-=1; else if(exp2(e+1)<=a) e+=1;
  float ulp=exp2(e-10);
  return sign(v)*floor(a/ulp+.5)*ulp;
}
float3 stored(float3 v) {
  return halfStore>.5 ? float3(exactHalf(v.x),exactHalf(v.y),exactHalf(v.z)) : v;
}
)";
const std::string kColor = std::string(kLightAlphaSksl) + R"(
float3 encode(float3 v) { float3 a=abs(v); return sign(v)*mix(12.92*a,1.055*pow(a,float3(.4166667))-.055,step(.0031308,a)); }
float3 decode(float3 e) { float3 a=abs(e); return sign(e)*mix(a/12.92,pow((a+.055)/1.055,float3(2.4)),step(.04045,a)); }
float3 bands(float4 c) {
  float3 v=encode(lightStraight(c,1e-6));
  return float3(dot(v,float3(.25,.5,.25)), .5*(v.r-v.b), dot(v,float3(-.25,.5,-.25)));
}
float3 rgb(float3 v) { return decode(float3(v.x+v.y-v.z,v.x+v.z,v.x-v.y-v.z)); }
float covered(float4 a,float4 b) { return float(a.a>1e-6 && b.a>1e-6 && abs(a.a-b.a)<.02); }
)";
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kLinear)) :
      SkShaders::Color(SK_ColorTRANSPARENT);
}
sk_sp<SkImage> render(SkSurface& target, sk_sp<SkShader> shader, int width, int height, SceneDrawMetrics& metrics) {
  if (!shader) return {};
  auto surface=target.makeSurface(working_surface_info(width,height));
  if (!surface) return {};
  ++metrics.effect_surface_allocations;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(std::move(shader));
  surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
// Averages a width x height pixel grid of `level` down to one pixel on the GPU
// (no readback), as a shader to read at float2(.5). The first reduction
// evaluates `level` directly, so a shader whose only consumer is this reduction
// needs no surface of its own; the final level stays unrendered for a consumer
// that reads it once.
sk_sp<SkShader> reduce_to_pixel_shader(SkSurface& target,sk_sp<SkShader> level,int width,int height,
    SceneDrawMetrics& metrics) {
  static const auto reduce=keying_runtime(R"(
    uniform shader source; uniform float2 extent;
    float4 main(float2 p) {
      // Fuse two 2x2 levels, preserving their partial-edge weighting while
      // avoiding an intermediate surface and half-float rounding per pair.
      float4 sum=float4(0); float groups=0; float2 origin=floor(p)*4;
      for(int y=0;y<2;++y) for(int x=0;x<2;++x) {
        float4 block=float4(0); float n=0;
        for(int j=0;j<2;++j) for(int i=0;i<2;++i) {
          float2 q=origin+float2(2*x+i,2*y+j)+.5;
          if(all(lessThan(q,extent))) { block+=float4(source.eval(q)); n+=1; }
        }
        if(n>0) { sum+=block/n; groups+=1; }
      }
      return sum/max(groups,1);
    }
  )");
  if(!reduce || !level) return {};
  while(width>1 || height>1) {
    SkRuntimeShaderBuilder r(reduce); r.child("source")=std::move(level);
    r.uniform("extent")=SkV2{float(width),float(height)};
    width=(width+3)/4;
    height=(height+3)/4;
    level=r.makeShader();
    if(width<=1 && height<=1) break;
    const auto result=render(target,level,width,height,metrics);
    if(!result) return {};
    level=raw(result);
  }
  return level;
}
// The same reduction rendered to a 1x1 image, for consumers that read it per pixel.
sk_sp<SkImage> reduce_to_pixel(SkSurface& target,sk_sp<SkShader> level,int width,int height,SceneDrawMetrics& metrics) {
  return render(target,reduce_to_pixel_shader(target,std::move(level),width,height,metrics),1,1,metrics);
}
sk_sp<SkImage> reduce_to_pixel(SkSurface& target,const sk_sp<SkImage>& image,SceneDrawMetrics& metrics) {
  if(!image) return {};
  if(image->width()<=1 && image->height()<=1) return image;
  return reduce_to_pixel(target,raw(image),image->width(),image->height(),metrics);
}
// Grayscale visualizer of how much each pixel changed (linear RGB distance).
// Auto gain normalizes by the mean change so subtle denoising becomes visible.
sk_sp<SkShader> difference_mask(SkSurface& target,const sk_sp<SkImage>& source,const sk_sp<SkImage>& denoised,
    bool auto_gain,SceneDrawMetrics& metrics) {
  static const auto energy=keying_runtime(kColor+R"(
    uniform shader source; uniform shader denoised;
    float4 main(float2 p) {
      float4 c=float4(source.eval(p)), d=float4(denoised.eval(p));
      if(lightWeight(c,1e-6)<=0) return float4(0);
      float3 a=lightStraight(c,1e-6), b=lightStraight(d,1e-6), e=a-b;
      return float4(dot(e,e)/3,0,0,1);
    }
  )");
  static const auto mask=keying_runtime(std::string(kLightAlphaSksl)+R"(
    uniform shader source; uniform shader energy; uniform shader stats; uniform float automatic;
    float4 main(float2 p) {
      float4 c=float4(source.eval(p)); float a=lightWeight(c,1e-6); if(a<=0) return float4(0);
      float4 s=float4(stats.eval(float2(.5)));
      float gain=automatic>.5 ? .3/max(sqrt(s.r/max(s.a,1e-6)),1e-5) : 1;
      float m=clamp(sqrt(max(float4(energy.eval(p)).r,0))*gain,0,1);
      return float4(float3(m)*a,c.a);
    }
  )");
  // Auto gain needs only the mean change: average 16x16 blocks of the
  // pointwise energy in one pass, then reduce those to a pixel that the mask
  // reads without another surface.
  static const auto blocks=keying_runtime(R"(
    uniform shader changes; uniform float2 extent;
    float4 main(float2 p) {
      float4 sum=float4(0); float n=0; float2 origin=floor(p)*16;
      for(int y=0;y<16;++y) for(int x=0;x<16;++x) {
        float2 q=origin+float2(x,y)+.5;
        if(all(lessThan(q,extent))) { sum+=float4(changes.eval(q)); n+=1; }
      }
      return sum/max(n,1);
    }
  )");
  if(!energy || !mask || !blocks || !denoised) return {};
  // The change energy is read pointwise, so it is evaluated where needed
  // instead of rendered to a surface of its own.
  SkRuntimeShaderBuilder e(energy); e.child("source")=raw(source); e.child("denoised")=raw(denoised);
  const auto changes=e.makeShader();
  if(!changes) return {};
  sk_sp<SkShader> stats;
  if(auto_gain) {
    const int width=(source->width()+15)/16, height=(source->height()+15)/16;
    SkRuntimeShaderBuilder m(blocks); m.child("changes")=changes;
    m.uniform("extent")=SkV2{float(source->width()),float(source->height())};
    const auto means=render(target,m.makeShader(),width,height,metrics);
    if(!means || !(stats=reduce_to_pixel_shader(target,raw(means),width,height,metrics))) return {};
  }
  SkRuntimeShaderBuilder b(mask); b.child("source")=raw(source); b.child("energy")=changes;
  b.child("stats")=stats ? stats : raw(nullptr); b.uniform("automatic")=auto_gain ? 1.F : 0.F;
  return b.makeShader();
}
// Noise profiles are float4(variance*65536*weight, weight) in one pixel; the
// scale keeps typical variances (1e-7..1e-5) out of the half-float subnormals.
// Statistics come from the flat 16x16 blocks of the source: blocks below twice
// the 30th percentile of total block energy, so up to ~70% of the frame may be
// texture or edges. An iterated trimmed mean has no stable answer on compressed
// video: codec-flattened blocks with zero energy pull it ever lower.
struct Profile final { sk_sp<SkImage> flat, noise; };
// Keeps the blocks of an energy image (float4(energy, weight) per block) that
// lie below twice its 30th percentile, as float4(energy*weight, weight).
sk_sp<SkImage> flat_blocks(SkSurface& target,const sk_sp<SkImage>& energy,SceneDrawMetrics& metrics) {
  // The percentile is bracketed in log2 energy; each pass counts the blocks
  // below three interior thresholds and keeps the quarter holding the target.
  static const auto count=keying_runtime(R"(
    uniform shader blocks; uniform shader bracket; uniform float first;
    float4 main(float2 p) {
      float4 b=float4(blocks.eval(p)); if(b.a<=0) return float4(0);
      float2 r=first>.5 ? float2(-20,16) : float4(bracket.eval(float2(.5))).rg;
      float t=log2(max(dot(b.rgb,float3(1)),1e-9));
      return float4(float3(lessThan(float3(t),r.x+(r.y-r.x)*float3(.25,.5,.75))),1);
    }
  )");
  static const auto narrow=keying_runtime(R"(
    uniform shader counts; uniform shader bracket; uniform float first;
    float4 main(float2 p) {
      float4 c=float4(counts.eval(float2(.5)));
      float2 r=first>.5 ? float2(-20,16) : float4(bracket.eval(float2(.5))).rg;
      float target=.3*c.a, step=(r.y-r.x)*.25;
      float quarter=c.x>=target ? 0 : c.y>=target ? 1 : c.z>=target ? 2 : 3;
      return float4(r.x+quarter*step,r.x+(quarter+1)*step,0,1);
    }
  )");
  static const auto select=keying_runtime(R"(
    uniform shader blocks; uniform shader bracket;
    float4 main(float2 p) {
      float4 b=float4(blocks.eval(p)); float2 r=float4(bracket.eval(float2(.5))).rg;
      float w=b.a>0 && dot(b.rgb,float3(1))<=2*exp2(.5*(r.x+r.y)) ? b.a : 0;
      return float4(b.rgb*w,w);
    }
  )");
  if(!count || !narrow || !select || !energy) return {};
  sk_sp<SkImage> bracket;
  for(int pass=0;pass<5;++pass) {
    SkRuntimeShaderBuilder c(count); c.child("blocks")=raw(energy); c.child("bracket")=raw(bracket);
    c.uniform("first")=pass ? 0.F : 1.F;
    // Read once by the 1x1 narrowing pass, so the final reduction stays a shader.
    auto counts=reduce_to_pixel_shader(target,c.makeShader(),energy->width(),energy->height(),metrics);
    if(!counts) return {};
    SkRuntimeShaderBuilder n(narrow); n.child("counts")=std::move(counts); n.child("bracket")=raw(bracket);
    n.uniform("first")=pass ? 0.F : 1.F;
    if(!(bracket=render(target,n.makeShader(),1,1,metrics))) return {};
  }
  SkRuntimeShaderBuilder s(select); s.child("blocks")=raw(energy); s.child("bracket")=raw(bracket);
  return render(target,s.makeShader(),energy->width(),energy->height(),metrics);
}
// Total pixel noise of a band image: the variance within each block
// captures blotchy compression noise as well as fine grain.
Profile profile(SkSurface& target,const sk_sp<SkImage>& source,SceneDrawMetrics& metrics) {
  static const auto blocks=keying_runtime(R"(
    uniform shader source; uniform float2 extent;
    float4 main(float2 p) {
      float3 first=float3(0), sum=float3(0), squares=float3(0); float n=0; float2 origin=floor(p)*16;
      for(int y=0;y<8;++y) for(int x=0;x<8;++x) {
        float2 q=origin+float2(2*x,2*y)+.5;
        if(any(greaterThan(q,extent))) continue;
        float4 c=float4(source.eval(q)); if(c.a<.999) continue;
        float3 b=c.rgb; if(n==0) first=b;
        b-=first; sum+=b; squares+=b*b; n+=1;
      }
      if(n<16) return float4(0);
      float3 m=sum/n;
      return float4(min(max(squares/n-m*m,float3(0))*(n/(n-1))*65536,float3(60000)),n/64);
    }
  )");
  if(!blocks) return {};
  SkRuntimeShaderBuilder b(blocks); b.child("source")=raw(source);
  b.uniform("extent")=SkV2{float(source->width()),float(source->height())};
  Profile result;
  result.flat=flat_blocks(target,render(target,b.makeShader(),(source->width()+15)/16,(source->height()+15)/16,metrics),metrics);
  if(result.flat) result.noise=reduce_to_pixel(target,result.flat,metrics);
  return result;
}
// Noise in one detail band of a band image (YCoCg in rgb, coverage in alpha):
// the residual of a B-spline smoothing at the band's dilation, averaged over
// the source's flat blocks. Residuals are taken on a 2x2 grid in a parallel
// pass, then averaged per 16x16 block.
sk_sp<SkImage> band_profile(SkSurface& target,const sk_sp<SkImage>& bands,const sk_sp<SkImage>& flat,
    float dilation,SceneDrawMetrics& metrics) {
  static const auto residual=keying_runtime(R"(
    uniform shader source; uniform float2 extent; uniform float dilation;
    float k(int i) { return i==0 ? .375 : i*i==1 ? .25 : .0625; }
    float4 main(float2 p) {
      float2 q=floor(p)*2+.5; float margin=2*dilation+.5;
      if(any(lessThan(q,float2(margin))) || any(greaterThan(q,extent-margin))) return float4(0);
      float4 c=float4(source.eval(q)); if(c.a<.999) return float4(0);
      float3 smooth=float3(0);
      for(int j=-2;j<=2;++j) for(int i=-2;i<=2;++i) smooth+=k(i)*k(j)*float4(source.eval(q+float2(i,j)*dilation)).rgb;
      float3 d=c.rgb-smooth; return float4(min(d*d*65536,float3(60000)),1);
    }
  )");
  static const auto blocks=keying_runtime(R"(
    uniform shader samples; uniform shader flatness; uniform float2 extent; uniform float reach;
    float4 main(float2 p) {
      float w=float4(flatness.eval(p)).a; if(w<=0) return float4(0);
      // The dilated kernel reaches past the block: its neighbours must be flat too.
      for(int y=-2;y<=2;++y) for(int x=-2;x<=2;++x)
        if(float(x*x)<=reach*reach && float(y*y)<=reach*reach && float4(flatness.eval(p+float2(x,y))).a<=0) return float4(0);
      float4 sum=float4(0); float2 origin=floor(p)*8;
      for(int y=0;y<8;++y) for(int x=0;x<8;++x) {
        float2 q=origin+float2(x,y)+.5;
        if(all(lessThan(q,extent))) sum+=float4(samples.eval(q));
      }
      return sum.a>=16 ? float4(sum.rgb/sum.a*w,w) : float4(0);
    }
  )");
  if(!residual || !blocks) return {};
  const int width=(bands->width()+1)/2, height=(bands->height()+1)/2;
  SkRuntimeShaderBuilder r(residual); r.child("source")=raw(bands); r.uniform("dilation")=dilation;
  r.uniform("extent")=SkV2{float(bands->width()),float(bands->height())};
  const auto samples=render(target,r.makeShader(),width,height,metrics); if(!samples) return {};
  SkRuntimeShaderBuilder b(blocks); b.child("samples")=raw(samples); b.child("flatness")=raw(flat);
  b.uniform("extent")=SkV2{float(width),float(height)}; b.uniform("reach")=std::ceil(2*dilation/16);
  return reduce_to_pixel(target,render(target,b.makeShader(),flat->width(),flat->height(),metrics),metrics);
}
struct Neighbour final { sk_sp<SkImage> image; std::optional<FlowField> flow; };
std::string input_key(const core::DrawItem& item,const core::EvaluatedEffect& effect,
    const core::EvaluatedTemporalSample& sample,core::Rect bounds,double scale) {
  std::ostringstream key; key<<std::setprecision(17)<<"denoise/linear-srgb/"<<item.owner.text()<<'/'<<effect.effect.text()
      <<'/'
      <<bounds.x<<'/'<<bounds.y<<'/'<<bounds.width<<'/'<<bounds.height<<'/'<<scale;
  key<<'/'<<effect.tag.text()<<'/'<<item.source.text()<<'/'<<item.generated_instance<<'/'<<item.instance_index
      <<'/'<<item.instance_source_index<<'/'<<item.member_index;
  const auto& w=item.world_matrix;key<<'/'<<w.a<<'/'<<w.b<<'/'<<w.c<<'/'<<w.d<<'/'<<w.tx<<'/'<<w.ty;
  const auto& m=sample.source.to_owner;
  key<<'/'<<m.a<<'/'<<m.b<<'/'<<m.c<<'/'<<m.d<<'/'<<m.tx<<'/'<<m.ty;
  // The cache validates both complete evaluated inputs (including pixels and
  // provenance). A direction-independent raster key permits adjacent-pair reuse.
  return key.str();
}
std::array<Neighbour,2> neighbours(SkSurface& target,const core::DrawItem& item,const core::EvaluatedEffect& effect,
    core::Rect bounds,double scale,core::EvaluationQuality quality,const sk_sp<SkImage>& source,SceneDrawMetrics& metrics,std::uint64_t pass) {
  std::array<Neighbour,2> result;
  if(!effect.denoise_input) return result;
  std::vector<const core::EvaluatedTemporalSample*> samples;
  for(const auto& s:effect.temporal_samples) if(s.source.item) samples.push_back(&s);
  std::ranges::sort(samples,[&](const auto* a,const auto* b) {
    const auto da=std::abs(a->frame-effect.temporal_frame), db=std::abs(b->frame-effect.temporal_frame);
    return da==db ? a->frame<b->frame : da<db; // Past wins equal-distance overlap.
  });
  std::vector<core::VideoProvenance> accepted;
  sk_sp<SkImage> canonical_current;
  // Neighbour and canonical rasters are internal inputs, not playback results.
  const PlaybackRenderSuspend internal_rasters;
  for(const auto* sample:samples) {
    if(accepted.size()==2) break;
    const auto provenance=core::video_input_provenance(*sample->source.item);
    if(!core::independent_video_inputs(*effect.denoise_input,provenance) ||
       std::ranges::any_of(accepted,[&](const auto& p){return !core::independent_video_inputs(p,provenance);})) continue;
    auto surface=target.makeSurface(working_surface_info(source->width(),source->height()));
    if(!surface) continue;
    ++metrics.effect_surface_allocations;
    auto& canvas=*surface->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
    canvas.scale(float(scale),float(scale)); canvas.translate(float(-bounds.x),float(-bounds.y));
    canvas.concat(sk_matrix(sample->source.to_owner));
    if(!draw_live_effect_item(canvas,*sample->source.item,quality,metrics,true)) continue;
    Neighbour n; n.image=surface->makeImageSnapshot();
    const bool canonical=!pass && effect.denoise_source && sample->source.to_owner==core::AffineTransform{};
    if(canonical && !canonical_current) {
      // The ordinary current input may have passed through a different layer
      // compositing surface. Rasterize both sides identically for retained flow;
      // otherwise a reciprocal hit can differ from a fresh estimate after seek.
      auto current_surface=target.makeSurface(working_surface_info(source->width(),source->height()));
      if(!current_surface) continue;
      ++metrics.effect_surface_allocations;
      auto& current_canvas=*current_surface->getCanvas();current_canvas.clear(SK_ColorTRANSPARENT);
      current_canvas.scale(float(scale),float(scale));current_canvas.translate(float(-bounds.x),float(-bounds.y));
      if(!draw_live_effect_item(current_canvas,*effect.denoise_source,quality,metrics,true)) continue;
      canonical_current=current_surface->makeImageSnapshot();
    }
    FlowSettings settings;
    const int tier=static_cast<int>(effect.video_denoise.quality);
    constexpr int shifts[]{2,1,0}, iterations[]{4,6,10}, levels[]{0,1,2}, refinements[]{0,3,5};
    settings.downscale_shift=shifts[tier]; settings.search_iterations=iterations[tier];
    settings.refine_levels=levels[tier]; settings.refine_iterations=refinements[tier];
    // Repeated accumulation changes the incoming raster within one evaluated
    // program; no retained flow may alias the input of another loop pass.
    // Fix estimation order even after eviction: shader rounding must not depend
    // on which direction first encountered the pair. Nonidentity mappings keep
    // the original order because the two frames then have different rasters.
    const bool reversed=canonical && sample->frame<effect.temporal_frame;
    const auto& flow_current=canonical?canonical_current:source;
    n.flow=cached_evaluated_flow(*target.getCanvas(),pass ? std::string{} : input_key(item,effect,*sample,bounds,scale),
        reversed?sample->source.item:effect.denoise_source,reversed?effect.denoise_source:sample->source.item,
        reversed?n.image:flow_current,reversed?flow_current:n.image,settings,metrics);
    if(n.flow) n.flow->reversed=reversed;
    if(!n.flow) continue;
    result[accepted.size()]=std::move(n); accepted.push_back(provenance);
  }
  return result;
}
const std::string kProfile = R"(
float3 variance(float4 model) {
  // Weight is the mean accepted block fraction; trimming routinely keeps only
  // a small share, so fall back to the default only when almost nothing remains.
  float confidence=clamp(model.a*256,0,1);
  return mix(float3(.0000001),max(model.rgb/max(model.a,1e-6),float3(.0001))/65536,confidence);
}
)";
// A premultiplied input as a band image (YCoCg in rgb, coverage in alpha).
sk_sp<SkImage> encoded(SkSurface& target,const sk_sp<SkImage>& image,SceneDrawMetrics& metrics) {
  static const auto program=keying_runtime(kExactHalf+kColor+R"(
    uniform shader source;
    // Alpha carries the light weight, so zero-alpha light is denoised too.
    float4 main(float2 p) {
      float4 c=float4(source.eval(p)); float w=lightWeight(c,1e-6);
      return w>0 ? float4(stored(bands(c)),w) : float4(0);
    }
  )");
  if(!program || !image) return {};
  SkRuntimeShaderBuilder b(program); b.child("source")=raw(image);
  b.uniform("halfStore")=full_precision_active() ? 0.F : 1.F;
  return render(target,b.makeShader(),image->width(),image->height(),metrics);
}
// Temporal fusion of band images (YCoCg in rgb, coverage in alpha), encoded
// once per frame rather than once per gathered sample.
sk_sp<SkImage> fusion(SkSurface& target,const sk_sp<SkImage>& source,const sk_sp<SkImage>& noise,
    const std::array<Neighbour,2>& neighbours,SceneDrawMetrics& metrics) {
  static const auto program=keying_runtime(kExactHalf+kColor+kProfile+R"(
    uniform shader source; uniform shader noise;
    uniform shader a; uniform shader b; uniform shader fa; uniform shader fb;
    uniform shader ra; uniform shader rb;
    uniform float2 extent; uniform float2 scales; uniform float2 enabled; uniform float2 reversed;
    float valid(float2 p) { return float(all(greaterThanEqual(p,float2(.5))) && all(lessThanEqual(p,extent-.5))); }
    // Catmull-Rom read of a warped neighbour: bilinear filtering at sub-pixel
    // flow offsets blurs detail that then passes the noise-relative match test.
    // Clamped to the central 2x2 texels so edges do not ring.
    float4 sharp0(float2 q) {
      float2 t=q-.5, i=floor(t), f=t-i;
      float2 w0=f*(-.5+f*(1-.5*f)), w1=1+f*f*(-2.5+1.5*f), w2=f*(.5+f*(2-1.5*f)), w3=f*f*(-.5+.5*f);
      float4 sum=float4(0), low=float4(65504), high=float4(-65504);
      for(int y=0;y<4;++y) for(int x=0;x<4;++x) {
        float wx=x==0?w0.x:x==1?w1.x:x==2?w2.x:w3.x, wy=y==0?w0.y:y==1?w1.y:y==2?w2.y:w3.y;
        float4 c=float4(a.eval(i+float2(x,y)-.5));
        sum+=wx*wy*c;
        if(x==1 || x==2) if(y==1 || y==2) { low=min(low,c); high=max(high,c); }
      }
      return clamp(sum,low,high);
    }
    float4 sharp1(float2 q) {
      float2 t=q-.5, i=floor(t), f=t-i;
      float2 w0=f*(-.5+f*(1-.5*f)), w1=1+f*f*(-2.5+1.5*f), w2=f*(.5+f*(2-1.5*f)), w3=f*f*(-.5+.5*f);
      float4 sum=float4(0), low=float4(65504), high=float4(-65504);
      for(int y=0;y<4;++y) for(int x=0;x<4;++x) {
        float wx=x==0?w0.x:x==1?w1.x:x==2?w2.x:w3.x, wy=y==0?w0.y:y==1?w1.y:y==2?w2.y:w3.y;
        float4 c=float4(b.eval(i+float2(x,y)-.5));
        sum+=wx*wy*c;
        if(x==1 || x==2) if(y==1 || y==2) { low=min(low,c); high=max(high,c); }
      }
      return clamp(sum,low,high);
    }
    float4 gather0(float2 p) {
      if(enabled.x<.5) return float4(0);
      float4 residual=float4(ra.eval(float2(.5)));float2 cut=reversed.x>.5?residual.ba:residual.rg;
      if(cut.x>.06 || (cut.y>.04 && cut.x>.75*cut.y)) return float4(0);
      float4 motion=float4(fa.eval(p*scales.x));float2 f=(reversed.x>.5?motion.ba:motion.rg)/scales.x, q=p+f;
      if(valid(q)<.5) return float4(0);
      motion=float4(fa.eval(q*scales.x));float2 back=(reversed.x>.5?motion.rg:motion.ba)/scales.x;
      float consistency=length(f+back);
      if(consistency>1.0) return float4(0);
      float4 current=float4(source.eval(p)), other=float4(a.eval(q));
      if(covered(current,other)<.5) return float4(0);
      // Both frames share the source's noise model.
      float3 own=variance(float4(noise.eval(float2(.5))));
      // Bilinear interpolation reduces independent noise variance.
      float2 fraction=fract(q-.5); float2 factors=fraction*fraction+(1-fraction)*(1-fraction);
      float3 varianceSum=own*(1+factors.x*factors.y);
      float error=0, count=0, edge=0;
      for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
        float2 d=float2(x,y); float4 c=float4(source.eval(p+d)), n=float4(a.eval(q+d));
        if(valid(p+d)*valid(q+d)*covered(c,n)<.5) return float4(0);
        float3 diff=c.rgb-n.rgb;
        error+=dot(diff*diff/varianceSum,float3(.333333)); count+=1;
        edge=max(edge,length(c.rgb-current.rgb));
      }
      error/=max(count,1);
      float weight=(1-smoothstep(1.5,5,error))*(1-smoothstep(.2,1,consistency));
      // Hair/chroma boundary rejection, relative to the measured noise floor so
      // grainy footage is not rejected as if every pixel were an edge.
      float sigma=sqrt(own.x+own.y+own.z);
      weight*=1-smoothstep(max(.025,4*sigma),max(.12,12*sigma),edge);
      return float4(sharp0(q).rgb*weight,weight);
    }
    float4 gather1(float2 p) {
      if(enabled.y<.5) return float4(0);
      float4 residual=float4(rb.eval(float2(.5)));float2 cut=reversed.y>.5?residual.ba:residual.rg;
      if(cut.x>.06 || (cut.y>.04 && cut.x>.75*cut.y)) return float4(0);
      float4 motion=float4(fb.eval(p*scales.y));float2 f=(reversed.y>.5?motion.ba:motion.rg)/scales.y, q=p+f;
      if(valid(q)<.5) return float4(0);
      motion=float4(fb.eval(q*scales.y));float2 back=(reversed.y>.5?motion.rg:motion.ba)/scales.y;
      float consistency=length(f+back);
      if(consistency>1.0) return float4(0);
      float4 current=float4(source.eval(p)), other=float4(b.eval(q));
      if(covered(current,other)<.5) return float4(0);
      // Both frames share the source's noise model.
      float3 own=variance(float4(noise.eval(float2(.5))));
      // Bilinear interpolation reduces independent noise variance.
      float2 fraction=fract(q-.5); float2 factors=fraction*fraction+(1-fraction)*(1-fraction);
      float3 varianceSum=own*(1+factors.x*factors.y);
      float error=0, count=0, edge=0;
      for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
        float2 d=float2(x,y); float4 c=float4(source.eval(p+d)), n=float4(b.eval(q+d));
        if(valid(p+d)*valid(q+d)*covered(c,n)<.5) return float4(0);
        float3 diff=c.rgb-n.rgb;
        error+=dot(diff*diff/varianceSum,float3(.333333)); count+=1;
        edge=max(edge,length(c.rgb-current.rgb));
      }
      error/=max(count,1);
      float weight=(1-smoothstep(1.5,5,error))*(1-smoothstep(.2,1,consistency));
      // Hair/chroma boundary rejection, relative to the measured noise floor so
      // grainy footage is not rejected as if every pixel were an edge.
      float sigma=sqrt(own.x+own.y+own.z);
      weight*=1-smoothstep(max(.025,4*sigma),max(.12,12*sigma),edge);
      return float4(sharp1(q).rgb*weight,weight);
    }
    float4 main(float2 p) {
      float4 c=float4(source.eval(p)); if(c.a<=1e-6) return float4(0);
      float4 x=gather0(p), y=gather1(p);
      return float4(stored((c.rgb+x.rgb+y.rgb)/(1+x.a+y.a)),c.a);
    }
  )");
  if(!program) return {};
  SkRuntimeShaderBuilder b(program);b.child("source")=raw(source);b.child("noise")=raw(noise);
  for(int i=0;i<2;++i) {
    const auto& n=neighbours[std::size_t(i)];
    b.child(i==0?"a":"b")=raw(n.image);
    b.child(i==0?"fa":"fb")=raw(n.flow?n.flow->flow:nullptr); b.child(i==0?"ra":"rb")=raw(n.flow?n.flow->residual:nullptr);
  }
  b.uniform("extent")=SkV2{float(source->width()),float(source->height())};
  b.uniform("scales")=SkV2{neighbours[0].flow?neighbours[0].flow->scale:1,neighbours[1].flow?neighbours[1].flow->scale:1};
  b.uniform("reversed")=SkV2{neighbours[0].flow && neighbours[0].flow->reversed?1.F:0.F,neighbours[1].flow && neighbours[1].flow->reversed?1.F:0.F};
  b.uniform("enabled")=SkV2{neighbours[0].flow?1.F:0.F,neighbours[1].flow?1.F:0.F};
  b.uniform("halfStore")=full_precision_active() ? 0.F : 1.F;
  return render(target,b.makeShader(),source->width(),source->height(),metrics);
}
sk_sp<SkShader> denoise_at(SkSurface& target,const core::DrawItem& item,const core::EvaluatedEffect& effect,
    core::Rect bounds,double scale,core::EvaluationQuality quality,const sk_sp<SkImage>& source,SceneDrawMetrics& metrics,std::uint64_t pass) {
  if(effect.denoise_pending) ++metrics.provisional_effect_stages;
  const auto current=encoded(target,source,metrics); if(!current) return {};
  const auto noise=profile(target,current,metrics); if(!noise.noise) return {};
  const auto nearby=neighbours(target,item,effect,bounds,scale,quality,source,metrics,pass);
  std::array<Neighbour,2> bands;
  for(std::size_t i=0;i<2;++i) if(nearby[i].flow) bands[i]={encoded(target,nearby[i].image,metrics),nearby[i].flow};
  auto level=fusion(target,current,noise.noise,bands,metrics); if(!level) return {};
  // Edge-avoiding a-trous wavelet smoothing: each level averages a dilated 5x5
  // B-spline neighbourhood, stopping at differences beyond the noise measured
  // in that band of the temporally fused image, so blotchy compression noise
  // several pixels wide is reached without crossing edges. Strength widens the
  // range; Detail narrows it on the fine bands where hair and texture live.
  static const auto smooth=keying_runtime(kExactHalf+kProfile+R"(
    uniform shader source; uniform shader noise; uniform shader strength; uniform shader chroma; uniform shader detail;
    uniform float dilation; uniform float shield; uniform float2 extent;
    float k(int i) { return i==0 ? .375 : i*i==1 ? .25 : .0625; }
    float4 main(float2 p) {
      float4 c=float4(source.eval(p)); if(c.a<=1e-6) return float4(0);
      float range=7.5*clamp(strength.eval(p).r,0,1)*(1-shield*clamp(detail.eval(p).r,0,1));
      float colour=1.25*range*clamp(chroma.eval(p).r,0,1);
      float luma_falloff=.5/max(range*range,1e-8), chroma_falloff=.5/max(colour*colour,1e-8);
      float3 inverse=1/variance(float4(noise.eval(float2(.5))));
      // The centre always contributes, so a pixel surrounded by edges keeps its value.
      float centre=k(0)*k(0), luma=centre*c.r, luma_weight=centre; float2 hue=centre*c.gb; float hue_weight=centre;
      for(int j=-2;j<=2;++j) for(int i=-2;i<=2;++i) {
        float2 q=p+float2(i,j)*dilation;
        if((i==0 && j==0) || any(lessThan(q,float2(0))) || any(greaterThan(q,extent))) continue;
        float4 n=float4(source.eval(q));
        if(n.a<=1e-6 || abs(n.a-c.a)>=.02) continue;
        float3 d=n.rgb-c.rgb; float distance=dot(d*d*inverse,float3(.333333)), h=k(i)*k(j);
        float a=h*exp(-distance*luma_falloff), b=h*exp(-distance*chroma_falloff);
        luma+=a*n.r; luma_weight+=a; hue+=b*n.gb; hue_weight+=b;
      }
      return float4(stored(float3(luma/luma_weight,hue/hue_weight)),c.a);
    }
  )");
  static const auto finish=keying_runtime(kExactHalf+kColor+R"(
    uniform shader source; uniform shader filtered; uniform shader strength; uniform shader chroma;
    float4 main(float2 p) {
      float4 c=float4(source.eval(p));float s=clamp(strength.eval(p).r,0,1);
      float w=lightWeight(c,1e-6); if(s<=0 || w<=0) return c;
      float3 a=bands(c),b=float4(filtered.eval(p)).rgb;float k=clamp(chroma.eval(p).r,0,1);
      // Low strengths also fade in the temporal contribution.
      float3 amount=clamp(4*float3(s,s*k,s*k),0,1);
      return float4(stored(clamp(rgb(mix(a,b,amount))*w,float3(-65504),float3(65504))),c.a);
    }
  )");
  if(!smooth || !finish) return {};
  constexpr float shields[]{.6F,.4F,.2F,0,0};
  sk_sp<SkShader> filtered;
  for(int j=0;j<5;++j) {
    const float dilation=float(1<<j);
    const auto band_noise=band_profile(target,level,noise.flat,dilation,metrics); if(!band_noise) return {};
    SkRuntimeShaderBuilder b(smooth);b.child("source")=raw(level);b.child("noise")=raw(band_noise);
    b.child("strength")=effect_parameter(effect,"video_denoise.strength",effect.video_denoise.strength,bounds,scale);
    b.child("chroma")=effect_parameter(effect,"video_denoise.chroma_strength",effect.video_denoise.chroma_strength,bounds,scale);
    b.child("detail")=effect_parameter(effect,"video_denoise.detail",effect.video_denoise.detail,bounds,scale);
    b.uniform("dilation")=dilation;b.uniform("shield")=shields[j];
    // The last level is evaluated inside the output pass, never stored.
    b.uniform("halfStore")=j<4 && !full_precision_active() ? 1.F : 0.F;
    b.uniform("extent")=SkV2{float(source->width()),float(source->height())};
    // The last level feeds the output directly instead of another surface.
    if(j==4) filtered=b.makeShader();
    else if(!(level=render(target,b.makeShader(),source->width(),source->height(),metrics))) return {};
  }
  SkRuntimeShaderBuilder b(finish);b.child("source")=raw(source);b.child("filtered")=std::move(filtered);
  b.uniform("halfStore")=full_precision_active() ? 0.F : 1.F;
  b.child("strength")=effect_parameter(effect,"video_denoise.strength",effect.video_denoise.strength,bounds,scale);
  b.child("chroma")=effect_parameter(effect,"video_denoise.chroma_strength",effect.video_denoise.chroma_strength,bounds,scale);
  return b.makeShader();
}
} // namespace
sk_sp<SkShader> video_denoise_shader(SkSurface& target,const core::DrawItem& item,const core::EvaluatedEffect& effect,
    core::Rect bounds,double scale,core::EvaluationQuality quality,const sk_sp<SkImage>& source,SceneDrawMetrics& metrics,std::uint64_t pass) {
  if(!source) return {};
  const bool mapped=std::ranges::any_of(effect.parameter_maps,[](const auto& m){return m.property=="video_denoise.strength";});
  if(effect.video_denoise.strength==0 && !mapped) return raw(source);
  // Grain lives on the footage's pixel grid. A magnified effect raster spreads
  // each grain over several pixels, where a few-pixel kernel only blurs it, so
  // filter on the source grid and resample the result to the raster.
  const auto grid=edge_smoothing_grid(item);
  const double density=grid.density, factor=scale/std::max(density,1e-9);
  sk_sp<SkShader> result;
  if(factor<=1.25 || !(density>0)) {
    result=denoise_at(target,item,effect,bounds,scale,quality,source,metrics,pass);
  } else {
    const double x0=grid.origin_x+std::floor((bounds.x-grid.origin_x)*density)/density;
    const double y0=grid.origin_y+std::floor((bounds.y-grid.origin_y)*density)/density;
    const int w=std::max(1,int(std::ceil((bounds.x+bounds.width-x0)*density)));
    const int h=std::max(1,int(std::ceil((bounds.y+bounds.height-y0)*density)));
    const core::Rect low_bounds{x0,y0,w/density,h/density};
    // Low pixel coordinate q maps to raster coordinate offset+q*factor.
    const SkV2 offset{float((x0-bounds.x)*scale),float((y0-bounds.y)*scale)};
    static const auto resample=keying_runtime(R"(
      uniform shader source; uniform float2 offset; uniform float factor;
      float4 main(float2 q) { return source.eval(offset+q*factor); }
    )");
    if(!resample) return {};
    SkRuntimeShaderBuilder down(resample);down.child("source")=raw(source);
    down.uniform("offset")=offset;down.uniform("factor")=float(factor);
    const auto low=render(target,down.makeShader(),w,h,metrics); if(!low) return {};
    const auto cleaned=render(target,denoise_at(target,item,effect,low_bounds,density,quality,low,metrics,pass),w,h,metrics);
    if(!cleaned) return {};
    static const auto correct=keying_runtime(kColor+R"(
      uniform shader source; uniform shader cleaned; uniform float2 offset; uniform float factor;
      float4 main(float2 p) {
        float4 c=float4(source.eval(p)); float w=lightWeight(c,1e-6); if(w<=0) return c;
        float2 q=(p-offset)/factor;
        // The footage holds no detail finer than its grid; adding back the
        // raster-minus-low residual would reintroduce resampled noise.
        float4 d=float4(cleaned.eval(q));
        float dw=lightWeight(d,1e-6); if(dw<=0) return c;
        float3 v=d.rgb/dw;
        return float4(clamp(v*w,float3(-65504),float3(65504)),c.a);
      }
    )");
    if(!correct) return {};
    SkRuntimeShaderBuilder up(correct);up.child("source")=raw(source);up.child("cleaned")=raw(cleaned);
    up.uniform("offset")=offset;up.uniform("factor")=float(factor);
    result=up.makeShader();
  }
  if(!result || !effect.video_denoise.show_difference) return result;
  return difference_mask(target,source,render(target,result,source->width(),source->height(),metrics),
      effect.video_denoise.auto_gain,metrics);
}
} // namespace vecto::renderer::detail
