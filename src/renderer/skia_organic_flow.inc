#include "skia_organic_flow_shaders.inc"

sk_sp<SkImage> organic_source_lookup(const std::vector<core::SplineProfilePoint>& profile) {
  struct Entry {std::vector<core::SplineProfilePoint> profile; sk_sp<SkImage> image;};
  struct Ring {std::array<Entry,8> entries; std::size_t next{};};
  auto& [entries,next]=render_caches().get<Ring>();
  for (const auto& entry:entries) if (entry.image && entry.profile==profile) return entry.image;
  std::array<std::array<float,4>,512> pixels{};
  for (std::size_t i=0;i<pixels.size();++i) {
    const double t=double(i)/511;
    pixels[i]={float(core::evaluate_spline_profile(profile,t).value_or(t)),0,0,1};
  }
  const auto info=SkImageInfo::Make(512,1,kRGBA_F32_SkColorType,kPremul_SkAlphaType);
  auto image=working_raster_image(SkPixmap(info,pixels.data(),info.minRowBytes()));
  entries[next]={profile,image}; next=(next+1)%entries.size(); return image;
}

bool organic_flow_step(SkSurface& destination,const core::EvaluatedEffect::DatamoshFrame& step,
    DatamoshRaster& current,const std::optional<DatamoshRaster>& previous,double fps,
    std::array<sk_sp<SkSurface>,2>& surfaces,std::size_t& cursor,std::size_t& queued_bytes,SceneDrawMetrics& metrics) {
  const auto runtime=organic_flow_runtime(); if (!runtime) return false;
  const auto& s=step.organic_flow;
  const auto inverse=core::inverse(step.organic_world); if (!inverse) return false;
  const auto& m=step.organic_world; const auto& inv=*inverse;
  const core::AffineTransform pixels{1/current.scale,0,0,1/current.scale,current.bounds.x,current.bounds.y};
  // A step whose source has no captured item (the caller then clears the raster) has no filter input.
  const auto domain=step.source.source.item && step.source.source.item->filter_input && s.noise.mapping==core::ScalarNoiseMapping::object_bounds
      ? core::compose(core::scalar_noise_mapping_transform(s.noise.mapping,step.organic_source_bounds),pixels)
      : core::compose(core::scalar_noise_mapping_transform(s.noise.mapping,step.organic_source_bounds,m),core::compose(inv,pixels));
  auto noise=scalar_noise_shader(s.noise,domain,core::EvaluationQuality::preview);
  auto lookup=organic_source_lookup(s.source_remap); if (!noise || !lookup) return false;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("sourceImage")=datamosh_image_shader(current.source,current,current);
  builder.child("noiseImage")=std::move(noise);
  builder.child("sourceRemap")=lookup->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kLinear));
  core::EvaluatedEffect parameters; parameters.parameter_maps=step.parameter_maps;
  const auto bind=[&](const char* child,const char* property,double base) {
    auto shader=effect_parameter(parameters,property,base,{},1); if (!shader) return false;
    builder.child(child)=std::move(shader); return true;
  };
  if (!bind("growth","organic_flow.growth",s.growth) || !bind("flow","organic_flow.flow",s.flow) ||
      !bind("influence","organic_flow.source_influence",s.source_influence) ||
      !bind("restoreAmount","organic_flow.restore",s.restore)) return false;
  builder.uniform("rasterOrigin")=SkV2{float(current.bounds.x*current.scale),float(current.bounds.y*current.scale)};
  builder.uniform("rasterScale")=float(current.scale);
  builder.uniform("ownerToWorld")=SkV4{float(m.a),float(m.c),float(m.b),float(m.d)};
  builder.uniform("worldToOwner")=SkV4{float(inv.a),float(inv.c),float(inv.b),float(inv.d)};
  const double cell=s.pattern_scale*.25*current.scale;
  builder.uniform("stepX")=SkV2{float(m.a*cell),float(m.b*cell)};
  builder.uniform("stepY")=SkV2{float(m.c*cell),float(m.d*cell)};
  builder.uniform("patternScale")=float(s.pattern_scale);
  builder.uniform("sourceChannel")=int(s.source_channel); builder.uniform("sourceInvert")=s.source_invert ? 1.F : 0.F;
  const bool initialize=!previous || !step.enabled;
  const double elapsed=previous ? (current.frame-previous->frame)*30/std::max(fps,1.) : 0;
  const double total=elapsed*s.speed;
  const int count=initialize ? 1 : std::max(1,int(std::ceil(total/.5)));
  builder.uniform("dt")=float(total/count); builder.uniform("restoreElapsed")=float(elapsed/count);
  builder.uniform("initialize")=initialize ? 1.F : 0.F;
  auto before=previous.value_or(current);
  if (!before.history) before.history=current.source;
  for (int i=0;i<count;++i) {
    // Bound in-flight work even at low timeline frame rates/high simulation speed.
    if (queued_bytes>=kDatamoshHistoryBudget) {
      if (auto* context=GrAsDirectContext(destination.recordingContext())) {
        context->flush(); if (!context->submit(GrSyncCpu::kYes) || context->oomed()) return false;
      }
      queued_bytes=0;
    }
    auto& target=surfaces[cursor++%surfaces.size()];
    if (!target || target->width()!=current.source->width() || target->height()!=current.source->height()) {
      target=destination.makeSurface(working_surface_info(current.source->width(),current.source->height()));
      if (!target) return false;
      ++metrics.effect_surface_allocations;
    }
    builder.child("historyImage")=datamosh_image_shader(before.history,before,current);
    // Store displacement in simulation pixels to keep half-floats finite even
    // for very large owner transforms; recover world vectors when sampling.
    builder.uniform("historyScale")=float(before.scale);
    auto shader=builder.makeShader(); if (!shader) return false;
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(std::move(shader));
    target->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
    current.history=target->makeImageSnapshot(); if (!current.history) return false;
    before=current; queued_bytes+=std::size_t(target->width())*target->height()*working_surface_bytes_per_pixel();
  }
  return true;
}
