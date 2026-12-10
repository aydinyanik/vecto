#include "skia_ink_bleed_shaders.inc"

// Ink keeps travelling after the source moves on. A front slows toward its limit
// (up to Reach stretched by paper and Feathering) and settles within twice that
// distance over its speed: Spread slowed by paper grain and by travel against the
// Gravity/Flow bias. The shader caps state ages at 8 seconds. Regions the source
// left longer ago hold final stains, so only the recent ones are simulated.
double ink_bleed_active_seconds(const core::EvaluatedEffect::DatamoshFrame& step) {
  constexpr double kMaximumAge=8;
  const auto& s=step.ink_bleed;
  double spread=s.spread,reach=s.reach;
  for (const auto& map:step.parameter_maps) {
    if (map.property=="ink_bleed.spread") spread=std::min(spread,map.support_minimum);
    if (map.property=="ink_bleed.reach") reach=std::max(reach,map.support);
  }
  const double grain=std::clamp(s.paper_grain,0.,1.);
  const double bias=std::min(.85,.75*std::clamp(s.gravity,0.,1.)+.5*std::clamp(s.flow,0.,1.));
  const double limit=(1+.45*grain)*(1+.8*std::clamp(s.feathering,0.,1.));
  const double slowest=spread*(1-.9*grain)*(1-bias*bias);
  // Plus the wet second in which Diffusion still mixes pigment.
  return slowest>0 ? std::min(kMaximumAge,2*limit*std::max(reach,0.)/slowest+1) : kMaximumAge;
}

// Aligned bounds rounded up to 128-pixel sizes: a moving source widens its window
// every step, and surfaces are recycled only at an unchanged size.
core::Rect ink_bleed_quantized(core::Rect bounds,double scale) {
  const double step=128/scale;
  bounds.width=std::ceil(bounds.width/step-1e-9)*step; bounds.height=std::ceil(bounds.height/step-1e-9)*step;
  return bounds;
}

// The stain's scale only ever drops, by quarter-octave levels: every change
// resamples the whole state, so a growing stain must change it rarely. Three
// stain-sized images (source within it, history and pigment) fit one checkpoint,
// including alignment and the window's and the stain's rounding to 128 pixels.
double ink_bleed_scale(core::Rect extent,double requested) {
  const double fit=datamosh_raster_scale(extent,requested,3,2*128+8);
  return fit>=requested ? requested : requested*std::exp2(-std::ceil(4*std::log2(requested/fit))/4);
}

// Sets the simulated window (unaligned bounds become the aligned window and its
// scale) and returns the aligned stain that holds it and every earlier region.
core::Rect ink_bleed_window(DatamoshRaster& current,const DatamoshRaster* previous,
    const core::EvaluatedEffect::DatamoshFrame& step,const core::EvaluatedDatamoshSource& recipe) {
  const bool reset=!previous || !step.enabled;
  // A step without a source has an empty region at the origin: it adds nothing.
  const bool sourced=bool(step.source.source.item);
  const auto own=current.bounds;
  std::optional<core::Rect> active;
  if (sourced) active=own;
  if (!reset) {
    const double since=current.frame-ink_bleed_active_seconds(step)*recipe.fps;
    for (const auto& entry:previous->recent) if (entry.first>since) {
      current.recent.push_back(entry);
      active=active ? core::united(*active,entry.second) : entry.second;
    }
  }
  if (sourced) current.recent.emplace_back(current.frame,own);
  const auto window=active.value_or(own);
  current.extent=reset ? window : core::united(previous->extent,window);
  current.scale=ink_bleed_scale(current.extent,recipe.raster_scale);
  current.bounds=ink_bleed_quantized(datamosh_aligned(window,current.scale),current.scale);
  const auto needed=core::united(datamosh_aligned(current.extent,current.scale),current.bounds);
  auto stain=ink_bleed_quantized(needed,current.scale);
  if (reset || current.scale!=previous->scale) return stain;
  const auto& old=previous->bounds;
  if (needed.x>=old.x && needed.y>=old.y &&
      needed.x+needed.width<=old.x+old.width && needed.y+needed.height<=old.y+old.height) return old;
  // Round toward the growth, so a source travelling left or up reallocates as rarely.
  if (needed.x<old.x) stain.x=needed.x+needed.width-stain.width;
  if (needed.y<old.y) stain.y=needed.y+needed.height-stain.height;
  return stain;
}

bool ink_bleed_step(SkSurface& destination,const core::EvaluatedEffect::DatamoshFrame& step,
    DatamoshRaster& current,core::Rect stain,const std::optional<DatamoshRaster>& previous,double fps,
    std::array<sk_sp<SkSurface>,9>& surfaces,std::size_t& cursor,std::size_t& stain_cursor,std::size_t& queued_bytes,
    SceneDrawMetrics& metrics) {
  const auto runtime=ink_bleed_runtime(),paper_runtime=ink_bleed_paper_runtime();
  if (!runtime || !paper_runtime) return false;
  const auto& s=step.ink_bleed;
  const auto& m=step.organic_world;
  // Paper is fixed to the canvas, so moving sources leave trails across one sheet.
  core::ScalarNoiseSettings paper;
  paper.frequency=std::min(core::kScalarNoiseObjectUnit/s.paper_scale,core::kScalarNoiseMaxFrequency);
  paper.seed=s.seed; paper.mapping=core::ScalarNoiseMapping::canvas;
  const core::AffineTransform pixels{1/current.scale,0,0,1/current.scale,current.bounds.x,current.bounds.y};
  // Flow is a larger, independent potential whose curl bends the bleed paths.
  core::ScalarNoiseSettings flow=paper;
  flow.frequency=std::min(core::kScalarNoiseObjectUnit/s.flow_scale,core::kScalarNoiseMaxFrequency);
  flow.seed=s.seed+7919; flow.octaves=3;
  const auto domain=core::compose(core::scalar_noise_mapping_transform(paper.mapping,{}),pixels);
  auto noise=scalar_noise_shader(paper,domain,core::EvaluationQuality::preview);
  auto flow_noise=scalar_noise_shader(flow,domain,core::EvaluationQuality::preview);
  if (!noise || !flow_noise) return false;
  // Both noises are static within a frame: bake them once instead of per pass.
  auto& paper_surface=surfaces[4];
  if (!paper_surface || paper_surface->width()!=current.source->width() || paper_surface->height()!=current.source->height()) {
    paper_surface=destination.makeSurface(working_surface_info(current.source->width(),current.source->height()));
    if (!paper_surface) return false;
    ++metrics.effect_surface_allocations;
  }
  {
    SkRuntimeEffectBuilder bake(paper_runtime);
    bake.child("paperNoise")=std::move(noise); bake.child("flowNoise")=std::move(flow_noise);
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(bake.makeShader());
    paper_surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  }
  const auto paper_image=paper_surface->makeImageSnapshot(); if (!paper_image) return false;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("sourceImage")=datamosh_image_shader(current.source,current,current);
  builder.child("paperImage")=paper_image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
  core::EvaluatedEffect parameters; parameters.parameter_maps=step.parameter_maps;
  const auto bind=[&](const char* child,const char* property,double base) {
    auto shader=effect_parameter(parameters,property,base,{},1); if (!shader) return false;
    builder.child(child)=std::move(shader); return true;
  };
  if (!bind("spread","ink_bleed.spread",s.spread) || !bind("reach","ink_bleed.reach",s.reach) ||
      !bind("dilution","ink_bleed.dilution",s.dilution)) return false;
  // Owner-local distances use the owner's mean scale; the grid itself is world-aligned.
  const double owner_scale=std::sqrt(std::abs(m.a*m.d-m.b*m.c));
  builder.uniform("rasterOrigin")=SkV2{float(current.bounds.x*current.scale),float(current.bounds.y*current.scale)};
  builder.uniform("rasterScale")=float(current.scale);
  builder.uniform("unitPixels")=float(owner_scale*current.scale);
  const double gravity=.75*std::clamp(s.gravity,0.,1.),angle=s.gravity_direction*std::numbers::pi/180;
  builder.uniform("gravity")=SkV2{float(std::cos(angle)*gravity),float(std::sin(angle)*gravity)};
  builder.uniform("paperGrain")=float(s.paper_grain); builder.uniform("diffusion")=float(s.diffusion);
  builder.uniform("feathering")=float(s.feathering); builder.uniform("density")=float(s.density);
  builder.uniform("decay")=float(s.decay);
  builder.uniform("flowAmount")=float(.5*std::clamp(s.flow,0.,1.));
  builder.uniform("flowPixels")=float(s.flow_scale*owner_scale*current.scale);
  const bool initialize=!previous || !step.enabled;
  const double seconds=previous ? (current.frame-previous->frame)/std::max(fps,1.) : 0;
  double spread=s.spread;
  for (const auto& map:step.parameter_maps) if (map.property=="ink_bleed.spread") spread=std::max(spread,map.support);
  // The nearest neighbours are one pixel away: no substep may advance the front further.
  const double advance=spread*owner_scale*current.scale*(1+std::min(.85,gravity+.5*std::clamp(s.flow,0.,1.)))*seconds;
  const int count=initialize ? 1 : std::clamp(int(std::ceil(advance/.9)),1,96);
  builder.uniform("dt")=float(seconds/count);
  builder.uniform("initialize")=initialize ? 1.F : 0.F;
  auto before=previous.value_or(current);
  for (int i=0;i<count;++i) {
    // Bound in-flight allocations. The state and stain surfaces are reused every
    // step, so only source captures count (see render_step): a sync every few
    // steps of a large window would stall the whole replay.
    if (queued_bytes>=kDatamoshHistoryBudget) {
      if (auto* context=GrAsDirectContext(destination.recordingContext())) {
        context->flush(); if (!context->submit(GrSyncCpu::kYes) || context->oomed()) return false;
      }
      queued_bytes=0;
    }
    const auto target=[&]()->SkSurface* {
      auto& surface=surfaces[cursor++%4];
      if (!surface || surface->width()!=current.source->width() || surface->height()!=current.source->height()) {
        surface=destination.makeSurface(working_surface_info(current.source->width(),current.source->height()));
        if (!surface) return nullptr;
        ++metrics.effect_surface_allocations;
      }
      return surface.get();
    };
    // Initial state has no history: decal-transparent children mean "not reached".
    // State is resampled by cell when the scale drops: a reached cell blended with
    // an unreached one would be a younger, shorter front that stops spreading.
    builder.child("historyImage")=before.history && previous ? datamosh_image_shader(before.history,before,current,{}) : SkShaders::Color(SK_ColorTRANSPARENT);
    builder.child("pigmentImage")=before.pigment && previous ? datamosh_image_shader(before.pigment,before,current,{}) : SkShaders::Color(SK_ColorTRANSPARENT);
    sk_sp<SkImage> results[2];
    for (int pass=0;pass<2;++pass) {
      auto* surface=target(); if (!surface) return false;
      builder.uniform("outputPigment")=float(pass);
      // The pigment pass reads this step's reached cells from the state pass.
      builder.child("stateImage")=pass ? results[0]->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{})
                                      : SkShaders::Color(SK_ColorTRANSPARENT);
      auto shader=builder.makeShader(); if (!shader) return false;
      SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(std::move(shader));
      surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
      results[pass]=surface->makeImageSnapshot(); if (!results[pass]) return false;
    }
    current.history=std::move(results[0]); current.pigment=std::move(results[1]);
    before=current;
  }
  current.window=current.bounds;
  if (stain==current.bounds) return true;
  // Write the window back into the stain; outside it the previous stain is final.
  const int width=int(std::lround(stain.width*current.scale)),height=int(std::lround(stain.height*current.scale));
  DatamoshRaster target; target.bounds=stain; target.scale=current.scale;
  const SkPoint offset{float(std::round((current.bounds.x-stain.x)*current.scale)),
                       float(std::round((current.bounds.y-stain.y)*current.scale))};
  for (int image=0;image<2;++image) {
    auto& surface=surfaces[5+stain_cursor%2*2+image];
    if (!surface || surface->width()!=width || surface->height()!=height) {
      surface=destination.makeSurface(working_surface_info(width,height));
      if (!surface) return false;
      ++metrics.effect_surface_allocations;
    }
    auto& canvas=*surface->getCanvas();
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc);
    const auto& old=image ? previous->pigment : previous->history;
    // A reset (no history, or a disabled step) starts a new stain from this window.
    if (previous && step.enabled && old) {
      paint.setShader(datamosh_image_shader(old,*previous,target,{}));
      canvas.drawPaint(paint); paint.setShader(nullptr);
    } else canvas.clear(SK_ColorTRANSPARENT);
    canvas.drawImage(image ? current.pigment : current.history,offset.x(),offset.y(),SkSamplingOptions{},&paint);
    metrics.draw_calls+=2;
    (image ? current.pigment : current.history)=surface->makeImageSnapshot();
    if (!(image ? current.pigment : current.history)) return false;
  }
  ++stain_cursor; current.bounds=stain;
  return true;
}
