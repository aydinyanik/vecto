#include "skia_streaks_sampling.inc"
#include "skia_streaks_source.inc"
#include "skia_streaks_emitters.inc"
bool draw_streak_projection(SkSurface& target,const core::EvaluatedEffect& effect,core::Rect bounds,
    double scale,core::EvaluationQuality quality,const sk_sp<SkImage>& highlights,
    const sk_sp<SkImage>& lengths,SkRect source,double support,SceneDrawMetrics& metrics) {
  static const auto runtime=effect_field_runtime((streak_sampling_source()+highlight_color_source()+R"(
    uniform float2 sourceSpan;
    uniform float maximumLength; uniform float emitterWidth; uniform float fade; uniform float dispersion; uniform float rayWeight; uniform int taps;
    float4 integrate(float2 q,float multiplier) {
      float length=maximumLength*multiplier;
      float low=max(q.x-sourceSpan.y,0),high=min(q.x-sourceSpan.x,length);
      if(high<=low) return float4(0);
      float interval=high-low;
      float lod=min(log2(max(interval/float(taps),1)),float(lastLevel));float4 sum=float4(0);
      for(int i=0;i<32;++i) {if(i>=taps) break;
        float t=(float(i)+.5)/float(taps);
        float travel=low+t*interval;
        float2 sample=q-float2(travel,0);float2 span=spanSample(sample,lod);
        float ratio=span.r/max(span.g,.000001);if(ratio<=0) continue;
        float u=travel/(length*ratio);
        float w=exp(-8*fade*u)*(1-smoothstep(.85,1,u));
        sum+=lineSample(sample,lod)*w*interval/max(2.5066283*emitterWidth,.0001);
      }
      return sum/float(taps);
    }
    float4 main(float2 p) {
      if(maximumLength<=0) return float4(0);
      float2 q=float2(dot(p,direction),dot(p,float2(-direction.y,direction.x)))+offset;
      float4 c=integrate(q,1);
      if(dispersion>0) {float4 r=integrate(q,1+.25*dispersion);float4 b=integrate(q,1-.25*dispersion);c.r=r.r;c.b=b.b;c.a=max(c.a,max(r.a,b.a));}
      return color_light(c,1)*rayWeight;
    }
  )").c_str());
  if(!runtime) return false;
  const int taps=quality==core::EvaluationQuality::interactive?16:quality==core::EvaluationQuality::preview?24:32;
  core::EvaluatedEffect additive;additive.type=core::EffectType::streaks;additive.blend_mode=core::BlendMode::add;
  target.getCanvas()->clear(SK_ColorTRANSPARENT);
  for(int ray=0;ray<effect.streaks_count;++ray) {
    const double angle=(effect.streaks_angle/180.+2.*ray/effect.streaks_count)*std::numbers::pi;
    const auto pyramid=streak_pyramid(target,highlights,lengths,source,angle,support*scale*1.25,taps,metrics);
    if(!pyramid) return false;
    SkRuntimeShaderBuilder builder(runtime);bind_highlight_color(builder,effect);
    for(int i=0;i<kStreakLevels;++i) {
      builder.child("line"+std::to_string(i))=pyramid->images[i] ? pyramid->images[i]->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear)) : SkShaders::Color(SK_ColorTRANSPARENT);
      builder.child("span"+std::to_string(i))=pyramid->lengths[i] ? pyramid->lengths[i]->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear)) : SkShaders::Color(SK_ColorTRANSPARENT);
    }
    builder.uniform("direction")=pyramid->direction;builder.uniform("offset")=pyramid->offset;
    builder.uniform("sourceSpan")=SkV2{0,float(pyramid->images[0]->width())};
    builder.uniform("lastLevel")=pyramid->last;builder.uniform("maximumLength")=float(support*scale);
    builder.uniform("emitterWidth")=float(effect.streaks_spacing*effect.streaks_width*scale/2.354820045);
    builder.uniform("fade")=float(effect.streaks_fade);builder.uniform("dispersion")=float(effect.streaks_dispersion);
    builder.uniform("rayWeight")=1.f/float(effect.streaks_count);builder.uniform("taps")=taps;
    SkPaint paint;paint.setShader(builder.makeShader());if(!paint.getShader()) return false;apply_light_blend(paint,additive);
    const auto beam=pyramid->source.makeOutset(1,1);const float right=beam.right()+float(support*scale*1.25);
    const auto point=[&](float x,float y) {return SkPoint{x*pyramid->direction.x()-y*pyramid->direction.y(),x*pyramid->direction.y()+y*pyramid->direction.x()};};
    SkPathBuilder path;path.moveTo(point(beam.left(),beam.top())).lineTo(point(right,beam.top())).lineTo(point(right,beam.bottom())).lineTo(point(beam.left(),beam.bottom())).close();
    target.getCanvas()->drawPath(path.detach(),paint);++metrics.draw_calls;
  }
  return true;
}

bool draw_streaks(SkSurface& target,const core::EvaluatedEffect& effect,core::Rect bounds,
    double scale,core::EvaluationQuality quality,const sk_sp<SkImage>& input,SceneDrawMetrics& metrics) {
  if(!input || effect.streaks_count<1 || effect.streaks_count>128) return false;
  const double support=field_support(effect,"blur_radius",effect.blur_radius);
  target.getCanvas()->clear(SK_ColorTRANSPARENT);if(support<=0) return true;
  auto source=streak_source_frame(effect,bounds,scale,input->width(),input->height());if(source.isEmpty()) return true;
  auto highlights=light_highlights(target,input,effect,metrics);if(!highlights) return false;
  auto emitters=streak_emitters(target,highlights,effect,bounds,scale,source,support,metrics);
  if(!emitters.colors || !emitters.lengths) return false;
  highlights=std::move(emitters.colors);auto lengths=std::move(emitters.lengths);
  const double reduction=streak_work_scale(source,support*scale,effect.streaks_count,quality);
  if(reduction>=1) {
    return draw_streak_projection(target,effect,bounds,scale,quality,highlights,lengths,source,support,metrics) &&
        apply_streak_intensity(target,effect,bounds,scale,metrics);
  }
  const int width=std::max(1,int(std::ceil(input->width()*reduction))),height=std::max(1,int(std::ceil(input->height()*reduction)));
  highlights=reduce_streak_source(target,highlights,reduction,width,height,metrics);
  lengths=reduce_streak_source(target,lengths,reduction,width,height,metrics);if(!highlights || !lengths) return false;
  auto work=target.makeSurface(working_surface_info(width,height));if(!work) return false;
  ++metrics.effect_surface_allocations;metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,std::size_t(width)*height*working_surface_bytes_per_pixel());
  source=streak_source_frame(effect,bounds,scale*reduction,width,height);
  if(!draw_streak_projection(*work,effect,bounds,scale*reduction,quality,highlights,lengths,source,support,metrics)) return false;
  const auto matrix=SkMatrix::Scale(float(1/reduction),float(1/reduction));
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(work->makeImageSnapshot()->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear),&matrix));
  target.getCanvas()->drawPaint(paint);++metrics.draw_calls;return apply_streak_intensity(target,effect,bounds,scale,metrics);
}
