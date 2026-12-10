struct SurfaceSourceCacheEntry {
  std::weak_ptr<const core::EvaluatedScene> scene;
  core::Point origin,frame;
  int width{},height{};
  std::uintptr_t backend{};
  sk_sp<SkImage> image;
};
struct SurfaceSourceCache : std::vector<SurfaceSourceCacheEntry> {};
auto& surface_source_cache() { return render_caches().get<SurfaceSourceCache>(); }
sk_sp<SkImage> surface_source_image(SkSurface& factory,const std::shared_ptr<const core::EvaluatedScene>& scene,
    core::Point origin,core::Point frame,core::EvaluationQuality quality,SceneDrawMetrics& metrics) {
  if (!scene) return {};
  const double edge=quality==core::EvaluationQuality::final?2048:quality==core::EvaluationQuality::preview?1024:512;
  const double scale=std::min(edge/std::max(frame.x,frame.y),
      double(std::max(factory.width(),factory.height()))/std::min(frame.x,frame.y));
  const int width=std::max(1,int(std::ceil(frame.x*scale))),height=std::max(1,int(std::ceil(frame.y*scale)));
  const auto backend=backend_identity(*factory.getCanvas());
  auto& cache=surface_source_cache();
  std::erase_if(cache,[](const auto& e) {return e.scene.expired();});
  for (const auto& e:cache) if (e.scene.lock()==scene && e.origin==origin && e.frame==frame &&
      e.width==width && e.height==height && e.backend==backend) return e.image;
  auto surface=factory.makeSurface(working_info(width,height));if (!surface) return {};
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,std::size_t(width)*height*8);
  auto& canvas=*surface->getCanvas();canvas.clear(SK_ColorTRANSPARENT);
  canvas.translate(width*.5f,height*.5f);canvas.scale(float(scale),float(scale));
  canvas.translate(float(-origin.x),float(-origin.y));
  core::CanvasProjection projection;projection.scale=1;projection.device_scale=1;
  const auto captured=draw_evaluated_scene(canvas,*scene,width,height,{},width,height,1,nullptr,nullptr,nullptr,false,&projection);
  metrics.gpu_readbacks += captured.gpu_readbacks;
  accumulate_quality_failures(metrics, captured);
  metrics.effect_surface_allocations+=captured.effect_surface_allocations;metrics.effect_stages+=captured.effect_stages;
  metrics.draw_calls+=captured.draw_calls;
  metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,captured.largest_effect_surface_bytes);
  auto image=surface->makeImageSnapshot();if (!image) return {};
  if (has_transient_failures(captured)) {
    return image;
  }
  // Weak source identities; at most eight images and 32 MiB of retained F16 pixels.
  std::size_t bytes=std::size_t(width)*height*8;
  for (const auto& e:cache) bytes+=std::size_t(e.width)*e.height*8;
  while (!cache.empty() && (cache.size()>=8 || bytes>32U*1024*1024)) {
    bytes-=std::size_t(cache.front().width)*cache.front().height*8;cache.erase(cache.begin());
  }
  cache.push_back({scene,origin,frame,width,height,backend,image});return image;
}
sk_sp<SkShader> surface_source_shader(const sk_sp<SkImage>& image,core::RasterTransformEdge edge) {
  if (!image) return SkShaders::Color(SK_ColorTRANSPARENT);
  const auto tile=edge==core::RasterTransformEdge::clamp?SkTileMode::kClamp:
      edge==core::RasterTransformEdge::repeat?SkTileMode::kRepeat:
      edge==core::RasterTransformEdge::mirror?SkTileMode::kMirror:SkTileMode::kDecal;
  const auto matrix=SkMatrix::Scale(1.f/image->width(),1.f/image->height());
  return image->makeShader(tile,tile,SkSamplingOptions(SkFilterMode::kLinear),&matrix);
}
sk_sp<SkShader> surface_response_shader(const std::vector<core::SplineProfilePoint>& points) {
  struct Entry {std::vector<core::SplineProfilePoint> points;sk_sp<SkImage> image;};
  struct Cache {std::array<Entry,8> entries;std::size_t next{};};
  auto& [cache,next]=render_caches().get<Cache>();
  sk_sp<SkImage> image;
  for (const auto& entry:cache) if (entry.image && entry.points==points) {image=entry.image;break;}
  if (!image) {
    std::array<std::array<float,4>,512> pixels{};
    for (std::size_t i=0;i<pixels.size();++i) {
      const auto value=float(std::clamp(core::evaluate_spline_profile(points,double(i)/511).value_or(0.),0.,1.));
      pixels[i]={value,0,0,1};
    }
    const auto info=SkImageInfo::Make(512,1,kRGBA_F32_SkColorType,kPremul_SkAlphaType);
    image=working_raster_image(SkPixmap(info,pixels.data(),info.minRowBytes()));
    cache[next]={points,image};next=(next+1)%cache.size();
  }
  return image?image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kLinear)):nullptr;
}
