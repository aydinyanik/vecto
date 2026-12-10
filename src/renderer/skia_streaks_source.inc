SkRect streak_source_frame(const core::EvaluatedEffect& effect,core::Rect bounds,
    double scale,int width,int height) {
  const auto source=effect.projected_source_bounds.empty()?bounds:effect.projected_source_bounds;
  auto frame=SkRect::MakeXYWH(float((source.x-bounds.x)*scale),float((source.y-bounds.y)*scale),
      float(source.width*scale),float(source.height*scale));
  const float pad=float(2+2.55*effect.streaks_spacing*effect.streaks_width*scale);
  frame.outset(pad,pad);
  if(!frame.intersect(SkRect::MakeWH(float(width),float(height)))) return SkRect::MakeEmpty();
  return frame;
}

double streak_work_scale(SkRect source,double reach,int count,core::EvaluationQuality quality) {
  // Bound the whole queued batch, not just one temporary ray. Ganesh retains
  // snapshots until submission, even after a local pyramid goes out of scope.
  const double side=source.width()+source.height();
  const double bytes=std::max(1.,side*side*.5)*count*32; // two images, geometric mip sums
  const double work=std::max(1.,side*(side+reach*1.25))*count;
  const double tier=quality==core::EvaluationQuality::interactive?1:quality==core::EvaluationQuality::preview?2:4;
  return std::min({1.,std::sqrt(tier*64*1024*1024/bytes),std::sqrt(tier*8*1024*1024/work)});
}

sk_sp<SkImage> reduce_streak_source(SkSurface& target,const sk_sp<SkImage>& image,double scale,
    int width,int height,SceneDrawMetrics& metrics) {
  auto surface=target.makeSurface(working_surface_info(width,height));if(!surface) return {};
  ++metrics.effect_surface_allocations;metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,std::size_t(width)*height*working_surface_bytes_per_pixel());
  surface->getCanvas()->clear(SK_ColorTRANSPARENT);surface->getCanvas()->scale(float(scale),float(scale));
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);
  // Prefilter before shrinking so subpixel HDR highlights and their lengths do
  // not disappear. Extraction already happened at the source resolution.
  const float sigma=float(.5/scale);paint.setImageFilter(SkImageFilters::Blur(sigma,sigma,nullptr));
  surface->getCanvas()->drawImage(image,0,0,SkSamplingOptions(SkFilterMode::kLinear),&paint);
  ++metrics.draw_calls;return surface->makeImageSnapshot();
}

bool apply_streak_intensity(SkSurface& target,const core::EvaluatedEffect& effect,
    core::Rect bounds,double scale,SceneDrawMetrics& metrics) {
  // Apply destination-owned Intensity once, keeping ray shaders at 16 samplers.
  const bool neutral=effect.light_intensity==1 && std::ranges::none_of(effect.parameter_maps,[](const auto& map) {
    return map.property=="light_intensity" && (map.minimum!=1 || map.maximum!=1);
  });
  if(neutral) return true;
  static const auto runtime=effect_field_runtime(R"(
    uniform shader image; uniform shader intensity;
    float4 main(float2 p) {
      float4 c=image.eval(p);float amount=max(intensity.eval(p).r,0);
      return float4(c.rgb*amount,c.a*min(amount,1));
    }
  )");
  if(!runtime) return false;
  SkRuntimeShaderBuilder builder(runtime);builder.child("image")=target.makeImageSnapshot()->makeShader(SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("intensity")=effect_parameter(effect,"light_intensity",effect.light_intensity,bounds,scale);
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(builder.makeShader());if(!paint.getShader()) return false;
  target.getCanvas()->drawPaint(paint);++metrics.draw_calls;return true;
}
