bool RetainedAppearanceCache::draw_appearance(
    SkCanvas& target, const core::DrawItem& item, core::EvaluationQuality quality,
    double device_scale, SceneDrawMetrics& metrics) {
  if (!item.path || item.appearance_layers.empty()) return false;
  // Slice 004's retained atlas stores clipped opaque fills. Style strokes,
  // opacity, and generator-owned unclipped layers use the direct ordered path
  // until the Slice 006 effect compositor grows an equivalent cache contract.
  if (std::ranges::any_of(item.appearance_layers, [](const auto& layer) {
        return layer.kind != core::AppearanceEntryKind::fill ||
            layer.material.type != core::FillMaterialType::solid ||
            layer.opacity != 1.0 ||
            layer.blend_mode != core::BlendMode::normal || !layer.clip_to_result;
      })) {
    ++metrics.retained_appearance_cache_bypasses;
    return false;
  }
  const auto parent = target.getLocalToDeviceAs3x3();
  bool live_clip_active = false;
  const auto begin_live_clip = [&] {
    if (live_clip_active) return;
    target.save();
    impl_->transient_capacity_live = true;
    target.clipPath(detail::recycled_transient_sk_path(
                        item.path, impl_->transient_result_path, metrics),
                    true);
    ++metrics.retained_clip_transient_paths;
    live_clip_active = true;
  };
  for (std::size_t first = 0; first < item.appearance_layers.size();
       first += kLayersPerChunk) {
    const auto last = std::min(first + kLayersPerChunk,
                               item.appearance_layers.size());
    std::vector<Tile> tiles;
    tiles.reserve(last - first);
    bool cacheable = true;
    for (std::size_t index = first; index < last; ++index) {
      Tile tile;
      if (!prepare_tile(item.appearance_layers[index], parent, tile)) {
        cacheable = false;
        break;
      }
      tiles.push_back(tile);
    }
    if (!cacheable || tiles.empty()) {
      ++metrics.retained_appearance_cache_bypasses;
      tiles.clear();
      for (std::size_t index = first; index < last; ++index) {
        if (!item.appearance_layers[index].path) continue;
        Tile tile;
        tile.layer = &item.appearance_layers[index];
        tiles.push_back(tile);
      }
      begin_live_clip();
      draw_direct_chunk(target, tiles, item.stale, metrics);
      continue;
    }
    auto key = make_key(tiles, quality, device_scale, item.stale);
    const auto key_hash = AppearanceKeyHash{}(key);
    if (live_clip_active) {
      auto found = impl_->entries.find(key);
      if (found != impl_->entries.end() && !entry_matches(found->second, tiles)) {
        impl_->erase(found, metrics);
        found = impl_->entries.end();
      }
      const std::string admission_owner = item.owner.text() + '#' +
          std::to_string(first / kLayersPerChunk);
      if (found == impl_->entries.end()) {
        ++metrics.retained_appearance_cache_misses;
        if (impl_->admit(admission_owner, key_hash, 1U, metrics)) {
          found = impl_->build(target, std::move(key), tiles, item.stale,
                               admission_owner, key_hash, metrics);
        }
      } else {
        found->second.sequence = ++impl_->sequence;
        impl_->record_hit(admission_owner, key_hash);
        ++metrics.retained_appearance_cache_hits;
      }
      if (found != impl_->entries.end()) {
        impl_->draw_entry(target, found->second, tiles);
      } else {
        ++metrics.retained_appearance_cache_bypasses;
        draw_direct_chunk(target, tiles, item.stale, metrics);
      }
      continue;
    }
    auto composite_key = make_composite_key(key, item.path, parent);
    const auto composite_key_hash = CompositeKeyHash{}(composite_key);
    auto composite = impl_->composites.find(composite_key);
    if (composite != impl_->composites.end() &&
        !entry_matches(composite->second, item.path, tiles)) {
      impl_->erase(composite, metrics);
      composite = impl_->composites.end();
    }
    const std::string admission_owner = item.owner.text() + '#' +
        std::to_string(first / kLayersPerChunk);
    const std::string clip_admission_owner = admission_owner + "#clip";
    if (composite != impl_->composites.end()) {
      composite->second.sequence = ++impl_->sequence;
      impl_->record_hit(clip_admission_owner, composite_key_hash);
      impl_->release_transient_capacity(metrics);
      ++metrics.retained_clip_cache_hits;
      impl_->draw_entry(target, composite->second, tiles);
      continue;
    }
    ++metrics.retained_clip_cache_misses;
    const bool admit_composite =
        impl_->admit(clip_admission_owner, composite_key_hash, 5U, metrics);
    auto found = impl_->entries.find(key);
    if (found != impl_->entries.end() && !entry_matches(found->second, tiles)) {
      impl_->erase(found, metrics);
      found = impl_->entries.end();
    }
    if (found == impl_->entries.end()) {
      ++metrics.retained_appearance_cache_misses;
      if (impl_->admit(admission_owner, key_hash, 1U, metrics)) {
        found = impl_->build(target, std::move(key), tiles, item.stale,
                             admission_owner, key_hash, metrics);
      }
      if (found == impl_->entries.end()) {
        ++metrics.retained_appearance_cache_bypasses;
        ++metrics.retained_clip_cache_bypasses;
        begin_live_clip();
        draw_direct_chunk(target, tiles, item.stale, metrics);
        continue;
      }
    } else {
      found->second.sequence = ++impl_->sequence;
      impl_->record_hit(admission_owner, key_hash);
      ++metrics.retained_appearance_cache_hits;
    }
    if (admit_composite) {
      composite = impl_->build_composite(
          target, std::move(composite_key), found->second, tiles,
          item.path, parent, clip_admission_owner, composite_key_hash, metrics);
    }
    if (composite != impl_->composites.end()) {
      impl_->draw_entry(target, composite->second, tiles);
    } else {
      ++metrics.retained_clip_cache_bypasses;
      begin_live_clip();
      impl_->draw_entry(target, found->second, tiles);
    }
  }
  if (live_clip_active) target.restore();
  metrics.retained_appearance_cache_entries =
      impl_->entries.size() + impl_->composites.size();
  metrics.retained_appearance_cache_bytes = impl_->bytes;
  metrics.retained_clip_cache_entries = impl_->composites.size();
  impl_->surface_pool.publish(metrics);
  return true;
}
