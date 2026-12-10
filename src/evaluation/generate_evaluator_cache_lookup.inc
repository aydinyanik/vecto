  bool cache_hit = false;
  std::vector<std::shared_ptr<const CanonicalPath>> cached_paths;
  // The cache entry that records or supplies selection-tagged outputs.
  GenerateCacheEntry* selection_cache = nullptr;
  // The key holds the inputs' content, so equal inputs from new objects also hit.
  if (auto* cached = cache_allowed ? generate_cache_.find(cache_key) : nullptr) {
    auto& hit = *cached;
    // Tagged outputs are valid only for the selection settings that made them.
    if (hit.selected_kind != generate.kind ||
        hit.selected_outline_mode != generate.outline_mode ||
        hit.selected_outputs != generate.selection_outputs) {
      for (auto& entry : hit.paths) entry.selected.reset();
      hit.selected_kind = generate.kind;
      hit.selected_outline_mode = generate.outline_mode;
      hit.selected_outputs = generate.selection_outputs;
    }
    for (const auto& entry : hit.paths) {
      // A recorded tagged output is published directly, so skip the copy.
      generated.paths.push_back({entry.selected ? CanonicalPath{} : *entry.path,
          static_cast<geometry::GenerateRole>(entry.role), entry.source_index});
      generated.paths.back().member_slot = entry.member_slot;
      cached_paths.push_back(entry.path);
    }
    generated.member_slots = hit.member_slots;
    selection_cache = &hit;
    cache_hit = true;
    ++update.generate_cache_hits;
  } else {
    ++update.generate_cache_misses;
  }
