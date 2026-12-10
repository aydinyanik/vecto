auto bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * working_surface_bytes_per_pixel();
for (const auto& style : style_key) for (const auto& effect : style.effects)
  bytes += effect_parameter_storage_bytes(effect);
if (material_texture) bytes += bytes / 3;  // its mipmap levels
// A result too large for the ordinary pool goes to the large one, whatever it was drawn
// from: otherwise every edit and every pan reruns the stacks of all large objects.
const bool retained_raster = tile_bounds || bytes > kEffectCacheBudget ||
    (draw_input && input_identity && optional_batch);
const bool admitted = !backdrop_dependent && (!draw_input || input_identity) &&
    (material_texture || bytes <= (retained_raster ? large_effect_cache_budget() : kEffectCacheBudget));
if (!admitted && core::interaction_trace_enabled())
  core::interaction_trace("EFFECT_REFUSED", "mb=%.1f large_budget_mb=%.1f backdrop=%d input_identity=%d",
      double(bytes) / 1048576.0, double(large_effect_cache_budget()) / 1048576.0, int(backdrop_dependent),
      int(!draw_input || bool(input_identity)));
if (admitted) {
  // A Material keeps one Output Size texture: a new one (an edit, another channel or Output
  // Size, another quality) replaces the old.
  if (material_texture)
    for (auto entry = cache.materials.begin(); entry != cache.materials.end();) {
      const auto next = std::next(entry);
      if (entry->owner == item.owner && entry->backend == backend) {
        cache.erase(entry);
        ++metrics.effect_cache_evictions;
      }
      entry = next;
    }
  if (!material_texture && retained_raster && !tile_bounds && !optional_batch) {
    // A large result is kept once per drawn item, input, quality and FX stack: an edited
    // program, a panned window and another zoom level replace the superseded raster instead
    // of pinning both in the large pool. The playback cache keeps the views already visited.
    // Another stack of the same item is not superseded: a temporal FX's input (the stack
    // up to it, captured at neighbouring frames) is reused by the next frame.
    // Tiles and retained-artwork batches cache distinct regions and coexist: they are
    // smaller than the ordinary budget, a whole large result is not.
    const auto occurrence = effect_occurrence(item);
    for (auto entry = cache.retained.begin(); entry != cache.retained.end();) {
      const auto next = std::next(entry);
      if (entry->bytes > kEffectCacheBudget && entry->owner == item.owner && entry->occurrence == occurrence &&
          entry->input_index == input_index &&
          entry->input_identity.lock() == input_identity && entry->backend == backend &&
          entry->quality == quality && same_effect_stack(entry->styles, style_key)) {
        cache.erase(entry);
        ++metrics.effect_cache_evictions;
      }
      entry = next;
    }
  }
  cache.insert({item.owner, item.path, item.appearance_layers,
      appearance_key, style_key, quality, bounds,
      grain_mapping_transform, raster_scale, backend, item.stale, image_previews_allowed(),
      item.independent_stroke_contours, image, bytes,
      ++cache.sequence, item.image_pixels, item.video_retime, input_identity, input_index, retained_raster,
      optional_batch ? current : nullptr, mask_source_keys, core::active_blend_mode_space(), key,
      full_precision_active(), wrap_identity, material_texture, effect_occurrence(item),
      item.paint_raster && item.path ? std::optional{core::path_fingerprint(*item.path)} : std::nullopt,
      item.paint_raster, item.raster_warp});
}
// A kept stage prefix replaces this item's earlier one (another boundary or picture).
if (stage_prefix.capture && (!draw_input || input_identity)) {
  const auto occurrence = effect_occurrence(item);
  for (auto* entries : {&cache.ordinary, &cache.retained})
    for (auto entry = entries->begin(); entry != entries->end();) {
      const auto next = std::next(entry);
      if (entry->stage_prefix && entry->owner == item.owner && entry->occurrence == occurrence &&
          entry->input_index == input_index && entry->input_identity.lock() == input_identity &&
          entry->backend == backend && entry->quality == quality) {
        cache.erase(entry);
        ++metrics.effect_cache_evictions;
      }
      entry = next;
    }
  auto prefix_styles = style_key;
  prefix_styles.front().effects.resize(stage_prefix.capture_at);
  const auto prefix_bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) *
      working_surface_bytes_per_pixel();
  const bool prefix_retained = prefix_bytes > kEffectCacheBudget;
  if (prefix_bytes <= (prefix_retained ? large_effect_cache_budget() : kEffectCacheBudget)) {
    cache.insert({item.owner, item.path, item.appearance_layers,
        appearance_key, std::move(prefix_styles), quality, bounds,
        grain_mapping_transform, raster_scale, backend, item.stale, image_previews_allowed(),
        item.independent_stroke_contours, stage_prefix.capture, prefix_bytes,
        ++cache.sequence, item.image_pixels, item.video_retime, input_identity, input_index, prefix_retained,
        nullptr, mask_source_keys, core::active_blend_mode_space(), key,
        full_precision_active(), wrap_identity, false, effect_occurrence(item),
        item.paint_raster && item.path ? std::optional{core::path_fingerprint(*item.path)} : std::nullopt,
        item.paint_raster, item.raster_warp, true});
  }
}
// Tiles must fit together; treating each as an ordinary FX entry would thrash
// the 32 MiB pool at high zoom. They share the large pool.
trim_effect_cache(cache, metrics);
metrics.effect_cache_entries = cache.size();
metrics.effect_cache_bytes = cache.bytes;
