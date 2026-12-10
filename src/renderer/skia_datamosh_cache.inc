constexpr std::size_t kDatamoshHistoryBudget=64U*1024U*1024U;  // one checkpoint; also all periodic anchors
// Latest states of every stream and lane together (each at most one checkpoint).
constexpr std::size_t kDatamoshCurrentBudget=4*kDatamoshHistoryBudget;

// `images`: F16 images per checkpoint (source and history, plus Ink Bleed pigment).
// `padding`: pixels each dimension may grow by alignment and rounding.
double datamosh_raster_scale(core::Rect bounds,double requested,int images=2,double padding=6) {
  const double width=std::max(1.,bounds.width),height=std::max(1.,bounds.height);
  // All F16 images must fit one checkpoint, including pixel alignment/padding.
  // Otherwise every advancing frame becomes an ever-longer cold replay.
  const double pixels=kDatamoshHistoryBudget/(8.*images);
  const double b=padding*(width+height),c=pixels-padding*padding;
  const double area_scale=2*c/(b+std::sqrt(b*b+4*width*height*c));
  return std::max(1e-6,std::min({requested,area_scale,(kMaximumEffectDimension-padding)/std::max(width,height)}));
}

struct DatamoshRaster final {
  sk_sp<SkImage> source, history;
  sk_sp<SkImage> pigment; // Ink Bleed only: premultiplied ink color.
  core::Rect bounds; // World-space, pixel-aligned at this sample's scale.
  double scale{1}, frame{};
  // Ink Bleed: history and pigment span the whole stain (`bounds`), while `source`
  // and the simulation cover only `window`, around the source regions in `recent`
  // whose ink can still move. `extent` is the unaligned union of every source
  // region since the stain started.
  core::Rect window, extent;
  std::vector<std::pair<double, core::Rect>> recent;
  // Reaction Diffusion: `history` is the chemical state on an owner-local grid
  // (`bounds`, `scale`), `steps` the steps simulated so far, and `partial` a frame
  // stopped at a live-draw deadline that the next draw continues.
  double steps{};
  bool partial{};
};
// World bounds snapped outward to the pixel grid of `scale`, with a 2-pixel margin.
core::Rect datamosh_aligned(core::Rect bounds,double scale) {
  const double left=std::floor(bounds.x*scale)-2,top=std::floor(bounds.y*scale)-2;
  const double width=std::max(1.,std::ceil((bounds.x+bounds.width)*scale)-left+2);
  const double height=std::max(1.,std::ceil((bounds.y+bounds.height)*scale)-top+2);
  return {left/scale,top/scale,width/scale,height/scale};
}
// Periodic anchors bound a seek or gap to one interval of replay. Space them so
// the whole playback range fits three quarters of the budget, 4 to 32 frames apart.
std::size_t datamosh_raster_bytes(const DatamoshRaster& raster) {
  std::size_t bytes{};
  for (const auto* image:{&raster.source,&raster.history,&raster.pigment})
    if (*image) bytes+=std::size_t((*image)->width())*(*image)->height()*8U;
  return bytes;
}
double datamosh_anchor_interval(const core::EvaluatedDatamoshSource& recipe,const DatamoshRaster& raster) {
  const double pair=double(datamosh_raster_bytes(raster));
  const double affordable=std::max(1.,std::floor(kDatamoshHistoryBudget*.75/pair));
  const double span=std::max(1.,recipe.end_frame-recipe.start_frame+1);
  return std::clamp(std::ceil(span/affordable),4.,32.);
}
struct DatamoshCheckpoint final {
  std::weak_ptr<const core::EvaluatedDatamoshSource> source;
  std::uintptr_t backend{};
  DatamoshRaster raster;
  std::size_t bytes{};
  std::uint64_t used{};
  bool anchor{};
  std::uint8_t lane{};  // datamosh_lane() of the draw that retained the latest state
};
struct DatamoshCache final {
  std::vector<DatamoshCheckpoint> checkpoints;
  std::uint64_t clock{};
};
DatamoshCache& datamosh_cache() { return render_caches().get<DatamoshCache>(); }
// Set only by live presentation (ProgressiveDrawScope); offline renders replay fully.
thread_local std::optional<std::chrono::steady_clock::time_point> datamosh_progressive_deadline;
thread_local bool progressive_gpu_wait{};  // ProgressiveDrawScope(budget, true): background cache warming
// Live presentation (1), background cache fill (2) and offline renders (0) replay one
// stream toward different frames; see retain_datamosh_checkpoint.
std::uint8_t datamosh_lane() { return progressive_gpu_wait ? 2 : datamosh_progressive_deadline ? 1 : 0; }
// Checkpoints of removed or superseded effects must not wait for the owner's
// next Datamosh draw to release their GPU images.
void prune_datamosh_cache() noexcept {
  auto& cache=datamosh_cache();
  std::erase_if(cache.checkpoints,[](const auto& c) {return c.source.expired();});
}
std::optional<DatamoshRaster> datamosh_checkpoint(
    const std::shared_ptr<const core::EvaluatedDatamoshSource>& source,std::uintptr_t backend,double frame) {
  auto& cache=datamosh_cache();
  std::erase_if(cache.checkpoints,[](const auto& c) {return c.source.expired();});
  DatamoshCheckpoint* best{};
  for (auto& c:cache.checkpoints) if (c.backend==backend && c.source.lock()==source && c.raster.frame<=frame &&
      (!best || c.raster.frame>best->raster.frame)) best=&c;
  if (!best) return std::nullopt;
  best->used=++cache.clock;
  return best->raster;
}
// Replay recipes drawn by `scene`. Recipes are interned by replay intent, so equal
// sets mean the same simulated content regardless of which evaluator produced it.
void datamosh_sources(const core::EvaluatedScene& scene,
    std::vector<std::weak_ptr<const core::EvaluatedDatamoshSource>>& sources) {
  const auto styles=[&](const std::vector<core::EvaluatedStyleProgram>& program) {
    for (const auto& style:program) for (const auto& fx:style.effects)
      if (fx.enabled && fx.temporal_ready && fx.datamosh_source) sources.push_back(fx.datamosh_source);
  };
  for (const auto& item:scene.items) {
    styles(item.style_program);
    if (item.filter_input) datamosh_sources(*item.filter_input,sources);
  }
  for (const auto& scope:scene.paint_scopes) styles(scope.filters);
}
// True when drawing this scene would replay more than one Datamosh step for some
// stream: its presentation would be provisional (a pause or seek away from history).
bool datamosh_catch_up(const core::EvaluatedScene& scene,std::uintptr_t backend) {
  const auto styles=[&](const std::vector<core::EvaluatedStyleProgram>& program) {
    for (const auto& style:program) for (const auto& fx:style.effects) {
      if ((fx.type!=core::EffectType::datamosh && fx.type!=core::EffectType::organic_flow && fx.type!=core::EffectType::ink_bleed &&
          !core::is_grid_simulation(fx.type)) || !fx.enabled || !fx.temporal_ready || !fx.datamosh_source) continue;
      const auto& recipe=fx.datamosh_source;
      const double integral=recipe->start_frame+std::floor(fx.temporal_frame-recipe->start_frame);
      const auto latest=datamosh_checkpoint(recipe,backend,integral);
      if (!latest || integral-latest->frame>1) return true;
    }
    return false;
  };
  for (const auto& item:scene.items)
    if (styles(item.style_program) || (item.filter_input && datamosh_catch_up(*item.filter_input,backend))) return true;
  return std::ranges::any_of(scene.paint_scopes,[&](const auto& scope) {return styles(scope.filters);});
}
void retain_datamosh_checkpoint(const std::shared_ptr<const core::EvaluatedDatamoshSource>& source,
    std::uintptr_t backend,const DatamoshRaster& raster,bool anchor) {
  const auto bytes=datamosh_raster_bytes(raster);
  const auto lane=datamosh_lane();
  auto& cache=datamosh_cache();
  // Each lane keeps its own latest state per stream: the live canvas at the playhead and
  // the cache fill behind or ahead of it would otherwise erase each other's state on every
  // draw, so each cold-replays from playback start and never completes a frame.
  std::erase_if(cache.checkpoints,[&](const auto& c) {
    return c.source.expired() || (c.backend==backend && c.source.lock()==source &&
        (c.raster.frame==raster.frame || (!anchor && !c.anchor && c.lane==lane)));
  });
  if (bytes>kDatamoshHistoryBudget) return;
  // Periodic anchors only speed seeks: they share one budget and never evict a latest
  // state. Latest states have their own budget, least recently used first: sibling
  // streams (Per Object, several FX) advance in turn and each needs its own.
  const auto budget=anchor ? kDatamoshHistoryBudget : kDatamoshCurrentBudget;
  std::size_t total=bytes;
  for (const auto& c:cache.checkpoints) if (c.anchor==anchor) total+=c.bytes;
  while (total>budget) {
    auto oldest=cache.checkpoints.end();
    for (auto c=cache.checkpoints.begin();c!=cache.checkpoints.end();++c)
      if (c->anchor==anchor && (oldest==cache.checkpoints.end() || c->used<oldest->used)) oldest=c;
    if (oldest==cache.checkpoints.end()) break;
    total-=oldest->bytes; cache.checkpoints.erase(oldest);
  }
  cache.checkpoints.push_back({source,backend,raster,bytes,++cache.clock,anchor,lane});
}

// Image pixel coordinates -> another world-space raster's pixel coordinates.
sk_sp<SkShader> datamosh_image_shader(const sk_sp<SkImage>& image,
    const DatamoshRaster& from,const DatamoshRaster& to,
    SkSamplingOptions sampling=SkSamplingOptions(SkFilterMode::kLinear)) {
  SkMatrix mapping;
  mapping.setScaleTranslate(float(to.scale/from.scale),float(to.scale/from.scale),
      float((from.bounds.x-to.bounds.x)*to.scale),float((from.bounds.y-to.bounds.y)*to.scale));
  return image->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,sampling,&mapping);
}
