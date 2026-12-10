  if (!cache_hit && cache_allowed) {
    GenerateCacheEntry entry;
    entry.selected_kind = generate.kind;
    entry.selected_outline_mode = generate.outline_mode;
    entry.selected_outputs = generate.selection_outputs;
    entry.member_slots = generated.member_slots;
    entry.inputs.reserve(items.size());
    for (const auto& item : items) entry.inputs.push_back(item.path);
    std::size_t bytes = 0;
    for (const auto& path : generated.paths) {
      entry.paths.push_back({std::make_shared<const CanonicalPath>(path.path),
          static_cast<std::uint8_t>(path.role), path.source_index, path.member_slot});
      cached_paths.push_back(entry.paths.back().path);
      bytes += canonical_path_bytes(*entry.paths.back().path);
    }
    // The new entry is the newest, so neither cap evicts it.
    selection_cache = &generate_cache_.insert_bounded(cache_key, generate.id.text(),
        owner_group(generate.id.text()), bytes, std::move(entry),
        kCacheEntriesPerOwner, kGenerateCacheEntries, kGenerateCacheBytes);
  }
