// Included inside renderer::detail's anonymous namespace by skia_effect_draw.cpp.
// Effect rasters owned by the bound RenderCaches. Lookups hash the cheap scalar
// identity of a draw (effect_lookup_key) and compare only the candidates in full.
// Which drawn item a result belongs to. The items a generator, an instance or a blend
// draws share their owner, so the owner alone does not name one of them.
struct EffectOccurrence final {
  core::Uuid source;
  std::uint32_t instance_index{}, instance_source_index{};
  std::optional<std::uint32_t> loom_strand;
  std::optional<core::Uuid> continuous_blend_owner;
  double continuous_blend_parameter{};
  bool generated_instance{};
  friend bool operator==(const EffectOccurrence&, const EffectOccurrence&) = default;
};
EffectOccurrence effect_occurrence(const core::DrawItem& item) {
  return {item.source, item.instance_index, item.instance_source_index, item.loom_strand,
          item.continuous_blend_owner, item.continuous_blend_parameter, item.generated_instance};
}

struct CachedEffect final {
  core::Uuid owner;
  std::weak_ptr<const core::CanonicalPath> path;
  std::vector<core::EvaluatedAppearanceLayer> layers;
  std::vector<core::EvaluatedAppearanceEntry> appearance;
  std::vector<core::EvaluatedStyleProgram> styles;
  core::EvaluationQuality quality{};
  core::Rect bounds{};
  core::AffineTransform canvas_mapping_transform{};
  double raster_scale{};
  std::uintptr_t backend{};
  bool stale{}, preview_images{};
  bool independent_stroke_contours{};
  sk_sp<SkImage> image;
  std::size_t bytes{};
  std::uint64_t sequence{};
  std::weak_ptr<const core::ImagePixels> source_image;
  std::weak_ptr<const core::VideoRetimeDraw> source_retime;  // fractional frame between A and B
  std::weak_ptr<const std::uint8_t> input_identity;
  std::size_t input_index{};
  bool retained_raster{};
  sk_sp<SkSurface> surface; // Reusable backing for optional retained artwork.
  std::vector<std::weak_ptr<const core::EvaluatedScene>> mask_sources;
  core::BlendModeSpace blend_space{};
  core::ContentFingerprint key;  // effect_lookup_key; candidates still compare in full
  bool full_precision{};  // the raster's surface format (Compositing Precision)
  WrapIdentity wrap{};  // EffectWrap::identity: wrap area the stack wrapped at
  bool material{};  // a Material's Output Size texture (skia_material_texture.hpp)
  EffectOccurrence occurrence;
  // A Paint Layer raster: its path content, pixels and warp (same_paint_layer).
  std::optional<core::ContentFingerprint> path_content;
  std::shared_ptr<const core::PaintRaster> paint_raster;
  std::weak_ptr<const core::RasterWarpMesh> raster_warp;
  // The stack's picture before FX `styles.front().effects.size()`, not a finished raster
  // (StagePrefix): only a stage prefix lookup reads it.
  bool stage_prefix{};
};

// A Paint Layer's path is its pixel bounds, rebuilt by every evaluation
// (make_paint_layer_item), so its address differs at each frame and in each temporal
// capture. Such a layer is the same when its bounds, pixels and warp are.
bool same_paint_layer(const CachedEffect& entry, const core::DrawItem& item) {
  if (!item.paint_raster || !entry.paint_raster || !item.path || !entry.path_content) return false;
  const auto& cached = *entry.paint_raster;
  const auto& live = *item.paint_raster;
  const bool same_pixels = entry.paint_raster == item.paint_raster ||
      (cached.density == live.density && cached.format == live.format &&
       cached.resampling == live.resampling && cached.floating == live.floating &&
       core::same_paint_tiles(cached.tiles, live.tiles));
  return same_pixels && entry.raster_warp.lock() == item.raster_warp &&
      *entry.path_content == core::path_fingerprint(*item.path);
}

using EffectEntries = std::list<CachedEffect>;
struct EffectCache final {
  // Most recently used first, so each pool evicts from its back. Material textures are kept
  // one per Material outside the two budgets; the VRAM pressure policy clears them with the rest.
  EffectEntries ordinary, retained, materials;
  std::unordered_multimap<core::ContentFingerprint, EffectEntries::iterator, core::ContentFingerprintHash> index;
  std::size_t bytes{}, retained_bytes{}, material_bytes{};
  // Surfaces of entries whose sources were deleted, reused by retained-artwork
  // batches of the same size until the next scene draw.
  std::vector<std::pair<std::uintptr_t, sk_sp<SkSurface>>> spare_surfaces;
  std::uint64_t sequence{};

  EffectEntries& pool(const CachedEffect& entry) {
    if (entry.material) return materials;
    return entry.retained_raster ? retained : ordinary;
  }
  [[nodiscard]] std::size_t size() const noexcept { return ordinary.size() + retained.size() + materials.size(); }
  // Bytes of the ordinary pool, the one kEffectCacheBudget bounds.
  [[nodiscard]] std::size_t ordinary_bytes() const noexcept { return bytes - retained_bytes - material_bytes; }
  void insert(CachedEffect entry) {
    auto& entries = pool(entry);
    entries.push_front(std::move(entry));
    index.emplace(entries.front().key, entries.begin());
    bytes += entries.front().bytes;
    if (entries.front().material) material_bytes += entries.front().bytes;
    else if (entries.front().retained_raster) retained_bytes += entries.front().bytes;
  }
  void erase(EffectEntries::iterator entry) {
    for (auto [first, last] = index.equal_range(entry->key); first != last; ++first)
      if (first->second == entry) { index.erase(first); break; }
    bytes -= entry->bytes;
    if (entry->material) material_bytes -= entry->bytes;
    else if (entry->retained_raster) retained_bytes -= entry->bytes;
    pool(*entry).erase(entry);
  }
};

EffectCache& effect_cache() { return render_caches().get<EffectCache>(); }

// What a lookup compares against a cached raster (effect_mismatch).
struct EffectLookup final {
  const core::DrawItem& item;
  bool draw_input{};
  const std::shared_ptr<const std::uint8_t>& input_identity;
  std::size_t input_index{};
  core::EvaluationQuality quality{};
  core::Rect bounds{};
  core::AffineTransform mapping{};
  double raster_scale{};
  std::uintptr_t backend{};
  WrapIdentity wrap{};
  core::BlendModeSpace blend_space{};
  bool full_precision{}, preview_images{};
  const std::vector<std::weak_ptr<const core::EvaluatedScene>>& mask_sources;
};

// The compared fields in comparison order: cheap scalars first, so the program
// comparisons run only for plausible hits. Names appear in the interaction trace.
inline constexpr std::array kEffectFields{
    "input", "source_image", "video_retime", "path", "quality", "bounds", "blend_space",
    "precision", "mapping", "scale", "previews", "wrap", "backend", "stale", "contours",
    "mask_sources", "layers", "appearance", "styles"};

// The index in kEffectFields of the first field in which a cached raster differs from a
// lookup; kEffectFields.size() when it matches.
std::size_t effect_mismatch(const CachedEffect& entry, const EffectLookup& lookup) {
  const auto& item = lookup.item;
  std::size_t field = 0;
  const auto differs = [&](bool equal) {
    if (equal) ++field;
    return !equal;
  };
  if (lookup.draw_input) {
    if (differs(lookup.input_identity && entry.input_identity.lock() == lookup.input_identity &&
                entry.input_index == lookup.input_index && entry.owner == item.owner)) return field;
    field += 3;  // source_image, video_retime and path key only rasters drawn from the item
  } else {
    if (differs(entry.input_identity.expired()) ||
        differs(entry.source_image.lock() == item.image_pixels) ||
        differs(entry.source_retime.lock() == item.video_retime) ||
        differs(entry.path.lock() == item.path || same_paint_layer(entry, item))) return field;
  }
  const bool scalars_differ =
      differs(entry.quality == lookup.quality) ||
      differs(entry.bounds == lookup.bounds) ||
      differs(entry.blend_space == lookup.blend_space) ||
      differs(entry.full_precision == lookup.full_precision) ||
      differs(entry.canvas_mapping_transform == lookup.mapping) ||
      differs(entry.raster_scale == lookup.raster_scale) ||
      differs(entry.preview_images == lookup.preview_images) ||
      differs(entry.wrap == lookup.wrap) ||
      differs(entry.backend == lookup.backend) ||
      differs(entry.stale == item.stale) ||
      differs(entry.independent_stroke_contours == item.independent_stroke_contours);
  if (scalars_differ) return field;
  const bool same_mask_sources = entry.mask_sources.size() == lookup.mask_sources.size() &&
      std::ranges::equal(entry.mask_sources, lookup.mask_sources, [](const auto& a, const auto& b) {
        return !a.expired() && a.lock() == b.lock();
      });
  if (differs(same_mask_sources) ||
      differs(entry.layers == item.appearance_layers) ||
      differs(matches_appearance_key(entry.appearance, item.appearance_program.view())) ||
      differs(matches_style_key(entry.styles, item.style_program))) return field;
  return field;
}

// The same FX, in the same order: an edit of their settings supersedes a raster, another
// stack of the same item (a temporal FX's input) does not.
bool same_effect_stack(const std::vector<core::EvaluatedStyleProgram>& a,
                       const std::vector<core::EvaluatedStyleProgram>& b) {
  return std::ranges::equal(a, b, [](const auto& left, const auto& right) {
    return left.tag == right.tag && left.definition == right.definition &&
        std::ranges::equal(left.effects, right.effects, [](const auto& x, const auto& y) {
          return x.effect == y.effect && x.tag == y.tag;
        });
  });
}

// Stage prefix rasters. In an animation where only the last FX of a stack change, the FX
// before them make the same picture on every frame. A render keeps that picture (the
// stack's state before the first FX that changed since the item's previous raster) and
// later renders start from it, running only the FX after it.
struct StagePrefix final {
  sk_sp<SkImage> image;      // start from this picture...
  std::size_t resume{};      // ...at this FX (0: render the whole stack)
  std::size_t capture_at{};  // keep the picture before this FX (0: keep none)
  sk_sp<SkImage> capture;    // filled by the stage loop (skia_fx_groups.inc)
};

// Stacks whose state between two top-level FX is only the picture: one style program of
// two or more ordinary stages, without groups, FX Graphs, branches, Lens Flare dirt
// stages, stages that read an earlier analysis image, or inspection previews.
bool stage_prefix_eligible(const core::DrawItem& item) {
  if (item.style_program.size() != 1) return false;
  const auto& effects = item.style_program.front().effects;
  if (effects.size() < 2) return false;
  return std::ranges::none_of(effects, [](const core::EvaluatedEffect& effect) {
    using core::EffectType;
    const auto type = effect.type;
    return effect.group || effect.branch_output || effect.branch_uncomposited ||
        effect.hsv_preview || effect.mask_preview || type == EffectType::group ||
        type == EffectType::fx_graph || type == EffectType::lens_flare ||
        type == EffectType::delta_keyer || type == EffectType::video_denoise;
  });
}

StagePrefix plan_stage_prefix(const EffectCache& cache, const EffectLookup& lookup) {
  const auto& styles = lookup.item.style_program;
  const auto count = styles.front().effects.size();
  const auto styles_field = kEffectFields.size() - 1;
  StagePrefix plan;
  const CachedEffect* previous{};
  for (const auto* entries : {&cache.ordinary, &cache.retained})
    for (const auto& entry : *entries) {
      if (entry.owner != lookup.item.owner || !entry.image) continue;
      if (effect_mismatch(entry, lookup) < styles_field) continue;  // another input, size or view
      if (entry.stage_prefix) {
        const auto at = entry.styles.front().effects.size();
        if (at > plan.resume && matches_style_prefix(entry.styles, styles)) {
          plan.image = entry.image;
          plan.resume = at;
        }
      } else if (same_effect_stack(entry.styles, styles) &&
                 (!previous || entry.sequence > previous->sequence)) {
        previous = &entry;
      }
    }
  const auto changed = previous ? first_changed_effect(previous->styles, styles) : 0;
  // A resumed render runs the FX from `resume` on, so it can keep a later boundary (the
  // FX between them stopped changing); an earlier one needs the next full render.
  if (changed > plan.resume && changed < count) plan.capture_at = changed;
  return plan;
}

// Interaction trace (docs/workflows/interaction-trace.md): why a lookup missed. Of the
// owner's cached rasters, the one that matched the most fields names the first field it
// differs in; "none" when the owner has no cached raster at all.
std::string effect_miss_reason(const EffectCache& cache, const EffectLookup& lookup) {
  const CachedEffect* closest{};
  std::size_t reached{};
  for (const auto* entries : {&cache.ordinary, &cache.retained, &cache.materials})
    for (const auto& entry : *entries) {
      if (entry.owner != lookup.item.owner || entry.stage_prefix) continue;
      const auto field = effect_mismatch(entry, lookup);
      if (!closest || field > reached) {
        closest = &entry;
        reached = field;
      }
    }
  if (!closest) return "none";
  if (reached == kEffectFields.size()) return "matched";
  std::string reason = kEffectFields[reached];
  if (reason == "styles")
    reason += ":" + style_key_difference(closest->styles, lookup.item.style_program);
  if (reason == "bounds" || reason == "scale") {
    const auto rect = [](const core::Rect& r) {
      char text[96];
      std::snprintf(text, sizeof(text), "%.3f,%.3f,%.3fx%.3f", r.x, r.y, r.width, r.height);
      return std::string(text);
    };
    char scales[64];
    std::snprintf(scales, sizeof(scales), "@%.6g/%.6g", closest->raster_scale, lookup.raster_scale);
    reason += ":" + rect(closest->bounds) + "/" + rect(lookup.bounds) + scales;
  }
  return reason;
}

// The large pool holds an eighth of the GPU memory budget, so that a scene's finished
// rasters survive an edit to another object instead of all being rendered again. Without
// a budget reading, and while the GPU memory policy waits for memory to free up
// (core::GpuMemoryPressure), it holds the fixed allowance.
std::size_t large_effect_cache_budget() {
  const auto status = core::GpuMemoryPressure::instance().status();
  if (!status.known || status.waiting) return kLargeInputCacheBudget;
  return std::max(kLargeInputCacheBudget, static_cast<std::size_t>(status.peak_budget / 8));
}

// Each pool is newest first, so its least recently used entry is at the back.
void trim_effect_cache(EffectCache& cache, SceneDrawMetrics& metrics) {
  const auto large_budget = large_effect_cache_budget();
  while (cache.retained_bytes > large_budget || cache.ordinary_bytes() > kEffectCacheBudget ||
         cache.size() > 128) {
    auto* pool = cache.retained_bytes > large_budget ? &cache.retained
        : cache.ordinary_bytes() > kEffectCacheBudget ? &cache.ordinary
        : cache.retained.empty() ? &cache.ordinary : cache.ordinary.empty() ? &cache.retained
        : cache.retained.back().sequence < cache.ordinary.back().sequence ? &cache.retained : &cache.ordinary;
    if (pool->empty()) break;
    const auto victim = std::prev(pool->end());
    if (core::interaction_trace_enabled())
      core::interaction_trace("EFFECT_EVICT", "reason=budget pool=%s mb=%.1f retained_mb=%.1f large_budget_mb=%.1f entries=%zu",
          pool == &cache.retained ? "large" : "ordinary", double(victim->bytes) / 1048576.0,
          double(cache.retained_bytes) / 1048576.0, double(large_budget) / 1048576.0, cache.size());
    cache.erase(victim);
    ++metrics.effect_cache_evictions;
  }
}

// Scalar identity of an effect draw. Inputs drawn by callback are keyed by
// owner and input slot; item rasters by path content, because instances that
// share a path and program share one raster.
core::ContentFingerprint effect_lookup_key(const core::DrawItem& item, bool draw_input,
    std::size_t input_index, core::EvaluationQuality quality, core::Rect bounds, double raster_scale,
    std::uintptr_t backend, const core::AffineTransform& mapping, core::BlendModeSpace space,
    const WrapIdentity& wrap) {
  core::ContentHasher key;
  key << draw_input << quality << bounds.x << bounds.y << bounds.width << bounds.height << raster_scale
      << backend << item.stale << image_previews_allowed() << item.independent_stroke_contours << space
      << full_precision_active()
      << mapping.a << mapping.b << mapping.c << mapping.d << mapping.tx << mapping.ty;
  for (const double value : wrap) key << value;
  if (draw_input) key << item.owner.text() << input_index;
  else if (item.path) key << core::path_fingerprint(*item.path);
  return key.finish();
}
