#include "skia_auto_gain.hpp"
#include "skia_playback_cache.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_histogram.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
constexpr auto channel_math = R"(
  float encode(float x) { return x <= .0031308 ? 12.92*x : 1.055*pow(x,1.0/2.4)-.055; }
  float decode(float x) { return x <= .04045 ? x/12.92 : pow((x+.055)/1.055,2.4); }
  float3 encoded_rgb(float4 c) {
    float3 rgb = max(lightStraight(c),float3(0));
    return clamp(float3(encode(rgb.r),encode(rgb.g),encode(rgb.b)),0,1);
  }
  float component(float3 c, int mode) {
    float high=max(c.r,max(c.g,c.b)), low=min(c.r,min(c.g,c.b));
    return mode==0 ? dot(c,float3(.2126,.7152,.0722)) : (high>0 ? (high-low)/high : 0);
  }
)";
sk_sp<SkRuntimeEffect> program(const char* source) {
  auto compiled = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + channel_math + source).c_str()));
  if (!compiled.effect) std::fprintf(stderr, "Auto Gain shader: %s\n", compiled.errorText.c_str());
  return std::move(compiled.effect);
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image, SkFilterMode filter = SkFilterMode::kNearest) {
  return image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(filter));
}
sk_sp<SkImage> render(SkCanvas& canvas, int width, int height, SkRuntimeEffectBuilder& builder,
                      SceneDrawMetrics& metrics) {
  auto shader = builder.makeShader();
  if (!shader) return {};
  auto surface = canvas.makeSurface(working_surface_info(width, height));
  if (!surface) return {};
  ++metrics.effect_surface_allocations;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(std::move(shader));
  surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
sk_sp<SkImage> extrema(SkCanvas& canvas, const sk_sp<SkImage>& input, const sk_sp<SkShader>& weight,
                        core::AutoGainMode mode, core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  static const auto runtime = program(R"(
    uniform shader image; uniform shader weight;
    uniform float2 extent; uniform float2 sampleScale; uniform float2 sampleOffset;
    uniform int first; uniform int mode;
    float4 main(float2 p) {
      float low=1, high=0, valid=0;
      for(int y=0;y<4;++y) for(int x=0;x<4;++x) {
        float2 cell=floor(p)*4+float2(x,y);
        if(cell.x>=extent.x || cell.y>=extent.y) continue;
        float2 q=floor(cell*sampleScale+sampleOffset)+.5;
        float4 v=float4(image.eval(q));
        if(first!=0) {
          if(lightWeight(v)<=0 || weight.eval(q).r<=0) continue;
          float c=component(encoded_rgb(v),mode); low=min(low,c); high=max(high,c); valid=1;
        } else if(v.b>0) { low=min(low,v.r); high=max(high,v.g); valid=1; }
      }
      return float4(low,high,valid,1);
    }
  )");
  if (!runtime) return {};
  auto current = input;
  // Pointer edits must not scan a multi-megapixel raster on every event. Sample
  // the original pixels (not averaged thumbnails); Preview/Final remain exact.
  const double ratio = quality == core::EvaluationQuality::interactive
      ? std::min(1., 256. / std::max(input->width(), input->height())) : 1.;
  int width = std::max(1, int(std::ceil(input->width()*ratio)));
  int height = std::max(1, int(std::ceil(input->height()*ratio)));
  bool first = true;
  do {
    SkRuntimeEffectBuilder builder(runtime);
    builder.child("image") = raw(current); builder.child("weight") = weight;
    builder.uniform("extent") = SkV2{float(width), float(height)};
    builder.uniform("sampleScale") = SkV2{width > 1 ? float(current->width()-1)/(width-1) : 0,
        height > 1 ? float(current->height()-1)/(height-1) : 0};
    builder.uniform("sampleOffset") = SkV2{width == 1 ? float(current->width()-1)*.5f : 0,
        height == 1 ? float(current->height()-1)*.5f : 0};
    builder.uniform("first") = int(first); builder.uniform("mode") = int(mode);
    current = render(canvas, (width+3)/4, (height+3)/4, builder, metrics);
    if (!current) return {};
    width = current->width(); height = current->height();
    first = false;
  } while (current->width() > 1 || current->height() > 1);
  return current;
}
sk_sp<SkImage> global_range(SkCanvas& canvas, const sk_sp<SkImage>& input,
    const sk_sp<SkShader>& weight, const core::AutoGainSettings& settings,
    core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  auto range = extrema(canvas, input, weight, settings.mode, quality, metrics);
  if (!range || (settings.trim_low == 0 && settings.trim_high == 0)) return range;
  application::HistogramRequest request;
  request.domain = settings.mode == core::AutoGainMode::luminosity
      ? application::HistogramDomain::luminosity : application::HistogramDomain::saturation;
  const auto distribution = histogram_surface(canvas, input, request, metrics, weight);
  if (!distribution) return {};
  static const auto runtime = program(R"(
    uniform shader exact; uniform shader bins; uniform float2 trims;
    float count(float i) { return bins.eval(float2(i+.5,.5)).r*64 + bins.eval(float2(i+258.5,.5)).r; }
    float4 main(float2 p) {
      float4 range=float4(exact.eval(float2(.5))); float total=0;
      for(int i=0;i<256;++i) total+=count(float(i));
      if(total<=0) return range;
      float sum=0, low=range.r, high=range.g;
      float a=trims.x*total, b=(1-trims.y)*total;
      for(int i=0;i<256;++i) {
        float n=count(float(i));
        if(n>0) {
          if(trims.x>0 && sum<=a && sum+n>a) low=(float(i)+(a-sum)/n)/256;
          if(trims.y>0 && sum<b && sum+n>=b) high=(float(i)+(b-sum)/n)/256;
        }
        sum+=n;
      }
      return float4(clamp(low,range.r,range.g),clamp(high,range.r,range.g),range.b,1);
    }
  )");
  if (!runtime) return {};
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("exact") = raw(range); builder.child("bins") = raw(distribution->makeImageSnapshot());
  builder.uniform("trims") = SkV2{float(settings.trim_low), float(settings.trim_high)};
  return render(canvas, 1, 1, builder, metrics);
}
sk_sp<SkImage> local_ranges(SkCanvas& canvas, const sk_sp<SkImage>& input, const sk_sp<SkShader>& weight,
    const core::AutoGainSettings& settings, double scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  static const auto runtime = program(R"(
    uniform shader image; uniform shader weight; uniform float2 extent; uniform float2 grid;
    uniform float radius; uniform float2 trims; uniform int mode;
    float4 main(float2 p) {
      float values[64]; float weights[64]; float low=1, high=0, total=0;
      float2 center=p*extent/grid;
      for(int i=0;i<64;++i) {
        float2 cell=(float2(mod(float(i),8),floor(float(i)/8))+.5)/8;
        float2 start=max(center-radius,float2(.5)), end=min(center+radius,extent-.5);
        float2 q=floor(mix(start,end,cell))+.5;
        float4 c=float4(image.eval(q));
        float w=lightWeight(c)*clamp(weight.eval(q).r,0,1);
        float v=component(encoded_rgb(c),mode); values[i]=v; weights[i]=w; total+=w;
        if(w>0) { low=min(low,v); high=max(high,v); }
      }
      if(total<=0) return float4(1,0,0,1);
      float2 begin=float2(low), end=float2(high);
      if(trims.x>0 || trims.y>0) for(int step=0;step<8;++step) {
        float2 mid=(begin+end)*.5, sum=float2(0);
        for(int i=0;i<64;++i) sum+=float2(values[i]<=mid.x ? weights[i] : 0, values[i]<=mid.y ? weights[i] : 0);
        float2 target=float2(trims.x,1-trims.y)*total;
        begin=float2(sum.x<target.x ? mid.x : begin.x,sum.y<target.y ? mid.y : begin.y);
        end=float2(sum.x<target.x ? end.x : mid.x,sum.y<target.y ? end.y : mid.y);
      }
      return float4(trims.x>0 ? (begin.x+end.x)*.5 : low,trims.y>0 ? (begin.y+end.y)*.5 : high,1,1);
    }
  )");
  if (!runtime) return {};
  const int side = quality == core::EvaluationQuality::interactive ? 32 : quality == core::EvaluationQuality::preview ? 64 : 128;
  const double ratio = double(side) / std::max(input->width(), input->height());
  const int width = std::max(1, int(std::ceil(input->width()*ratio))), height = std::max(1, int(std::ceil(input->height()*ratio)));
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = raw(input); builder.child("weight") = weight;
  builder.uniform("extent") = SkV2{float(input->width()), float(input->height())};
  builder.uniform("grid") = SkV2{float(width), float(height)};
  builder.uniform("radius") = float(settings.radius * scale);
  builder.uniform("trims") = SkV2{float(settings.trim_low), float(settings.trim_high)};
  builder.uniform("mode") = int(settings.mode);
  return render(canvas, width, height, builder, metrics);
}
sk_sp<SkShader> remap_table(const std::vector<core::SplineProfilePoint>& points) {
  struct Entry { std::vector<core::SplineProfilePoint> points; sk_sp<SkShader> table; };
  struct Cache { std::array<Entry, 8> entries; std::size_t next{}; };
  auto& cache = render_caches().get<Cache>(); // 8 x 8 KiB, no input raster retention
  for (const auto& entry : cache.entries) if (entry.table && entry.points == points) return entry.table;
  std::array<SkColor4f, 1024> pixels;
  for (std::size_t i=0; i<pixels.size(); ++i) {
    const double x = double(i) / (pixels.size()-1);
    pixels[i] = {float(core::evaluate_spline_profile(points,x).value_or(x)),0,0,1};
  }
  const auto info = SkImageInfo::Make(1024,1,kRGBA_F32_SkColorType,kPremul_SkAlphaType);
  const auto image = working_raster_image(SkPixmap(info,pixels.data(),sizeof(pixels)));
  if (!image) return {};
  auto table = raw(image,SkFilterMode::kLinear);
  cache.entries[cache.next] = {points,table}; cache.next = (cache.next+1)%cache.entries.size();
  return table;
}
}
bool draw_auto_gain_stage(SkSurface& destination, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input, core::Rect bounds, double scale, core::EvaluationQuality quality,
    SceneDrawMetrics& metrics, HistogramProbe* histogram) {
  const auto& settings = effect.auto_gain;
  auto analysis = input;
  core::Rect analysis_bounds = bounds;
  double analysis_scale = scale;
  core::EvaluatedEffect reference;
  const core::EvaluatedEffect* analysis_effect = &effect;
  if (settings.use_reference_frame) {
    if (effect.temporal_samples.empty() || !effect.temporal_samples.front().source.item) {
      destination.getCanvas()->drawImage(input,0,0); ++metrics.draw_calls; return true;
    }
    const auto& item = *effect.temporal_samples.front().source.item;
    const auto inverse = core::inverse(item.world_matrix);
    if (!inverse) return false;
    analysis_bounds = core::transformed_bounds(item.visual_bounds,*inverse);
    if (analysis_bounds.empty()) { destination.getCanvas()->drawImage(input,0,0); return true; }
    analysis_scale = std::min(scale,8192. / std::max(analysis_bounds.width,analysis_bounds.height));
    const int width = std::max(1,int(std::ceil(analysis_bounds.width*analysis_scale)));
    const int height = std::max(1,int(std::ceil(analysis_bounds.height*analysis_scale)));
    auto surface = destination.makeSurface(working_surface_info(width,height));
    if (!surface) return false;
    ++metrics.effect_surface_allocations;
    auto& canvas = *surface->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
    canvas.scale(float(analysis_scale),float(analysis_scale));
    canvas.translate(float(-analysis_bounds.x),float(-analysis_bounds.y));
    // A source of another time is not part of this frame: never retain it in the playback cache.
    const PlaybackRenderSuspend other_time;
    if (!draw_live_effect_item(canvas,item,quality,metrics,true)) return false;
    analysis = surface->makeImageSnapshot();
    reference.parameter_maps = effect.auto_gain_reference_maps;
    analysis_effect = &reference;
  }
  const auto weight = effect_parameter(*analysis_effect,"auto_gain.analysis_mask",1,analysis_bounds,analysis_scale);
  if (!weight) return false;
  auto& canvas = *destination.getCanvas();
  const auto ranges = settings.local_adaptation
      ? local_ranges(canvas,analysis,weight,settings,analysis_scale,quality,metrics)
      : global_range(canvas,analysis,weight,settings,quality,metrics);
  const auto table = remap_table(settings.remap);
  if (!ranges || !table) return false;
  if (histogram && histogram->needed()) {
    const auto overview = settings.local_adaptation ? global_range(canvas,analysis,weight,settings,quality,metrics) : ranges;
    histogram->sample(canvas,effect.effect,analysis,metrics,weight,overview,true);
  }
  static const auto runtime = program(R"(
    uniform shader image; uniform shader ranges; uniform shader remap;
    uniform float2 rangeScale; uniform float2 outputRange; uniform float midtone;
    uniform float protection; uniform int mode;
    half4 main(float2 p) {
      half4 original=image.eval(p); float coverage=lightWeight(float4(original));
      if(coverage<=0) return original;
      float4 range=float4(ranges.eval(p*rangeScale));
      if(range.b<=0 || range.g-range.r<1e-5) return original;
      float3 rgb=encoded_rgb(float4(original)); float value=component(rgb,mode);
      float t=clamp((value-range.r)/(range.g-range.r),0,1);
      t=pow(t,log(.5)/log(midtone)); t=clamp(remap.eval(float2(t*1023+.5,.5)).r,0,1);
      float target=mix(outputRange.x,outputRange.y,t);
      if(mode==0) {
        rgb=target<value ? rgb*target/max(value,1e-12) : rgb+(1-rgb)*(target-value)/max(1-value,1e-12);
      } else {
        if(value<=1e-6) return original;
        if(protection>=0) target=mix(value,target,smoothstep(0,max(protection,1e-6),value));
        float v=max(rgb.r,max(rgb.g,rgb.b)); rgb=float3(v)+(rgb-float3(v))*(target/value);
      }
      rgb=clamp(rgb,0,1);
      return half4(half3(float3(decode(rgb.r),decode(rgb.g),decode(rgb.b))*coverage),original.a);
    }
  )");
  if (!runtime) return false;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = raw(input); builder.child("ranges") = raw(ranges,SkFilterMode::kLinear);
  builder.child("remap") = table;
  builder.uniform("rangeScale") = SkV2{float(ranges->width())/input->width(),float(ranges->height())/input->height()};
  builder.uniform("outputRange") = SkV2{float(settings.output_low),float(settings.output_high)};
  builder.uniform("midtone") = float(settings.midtone);
  builder.uniform("protection") = settings.protect_neutrals ? float(settings.neutral_threshold) : -1.f;
  builder.uniform("mode") = int(settings.mode);
  auto shader = builder.makeShader(); if (!shader) return false;
  SkPaint paint; paint.setShader(std::move(shader)); paint.setBlendMode(SkBlendMode::kSrc);
  canvas.drawPaint(paint); ++metrics.draw_calls;
  return true;
}
}
