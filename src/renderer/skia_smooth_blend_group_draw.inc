    // Batched draws bypass the per-item path that draws a seamless board's wrapped copies.
    const bool seamless_copies = detail::seamless_artboard_active();
    const auto draw_blend_group = [&](std::span<const core::DrawItem> samples) {
      const bool common_compositing = std::ranges::all_of(samples,
          [&](const core::DrawItem& sample) {
            return sample.composite_scopes == samples.front().composite_scopes;
          });
      transition_scopes(samples.front());
      draw_item(samples.front(), *board_inverse);
      if (common_compositing && !seamless_copies && detail::draw_smooth_blend_mesh(
              canvas, samples, *board_inverse, projection,
              device_scale, scene.quality, metrics)) {
        if (samples.size() > 2) metrics.items_visited += samples.size() - 2;
        draw_item(samples.back(), *board_inverse);
      } else {
        for (std::size_t sample = 1; sample < samples.size(); ++sample) {
          transition_scopes(samples[sample]);
          draw_item(samples[sample], *board_inverse);
        }
      }
    };
    const bool draw_all_items = full_redraw || (!planned && dirty_item_indices.empty());
    std::unordered_set<std::string> dirty_blends;
    std::unordered_set<std::size_t> dirty_items;
    if (!draw_all_items) {
      for (const auto index : dirty_item_indices) {
        if (index >= scene.items.size()) continue;
        dirty_items.insert(index);
        if (scene.items[index].continuous_blend_owner)
          dirty_blends.insert(scene.items[index].continuous_blend_owner->text());
      }
    }
    // Batches span at most the contiguous dirty run at `index`. Indices only grow,
    // so each run is scanned once rather than again for every rejected item.
    std::size_t dirty_run_end{};
    const auto batch_end = [&](std::size_t index) {
      if (draw_all_items) return std::min(scene.items.size(), index + 4096);
      if (dirty_run_end <= index) {
        dirty_run_end = index + 1;
        while (dirty_run_end < scene.items.size() && dirty_items.contains(dirty_run_end)) ++dirty_run_end;
      }
      return std::min(dirty_run_end, index + 4096);
    };
    // A damaged batch population is drawn whole from its cached raster: the damage
    // clip hides undamaged members, and a dirty subset would miss the cache and
    // re-rasterize unchanged members every frame. Never rewind over drawn items.
    std::size_t drawn_end{};
    const auto population_start = [&](std::size_t index) {
      const auto& item = scene.items[index];
      auto start = index;
      while (start > drawn_end && index - start + 1 < 4096) {
        const auto& previous = scene.items[start - 1];
        if (previous.owner != item.owner || previous.artboard_owner != item.artboard_owner ||
            previous.composite_scopes != item.composite_scopes) break;
        --start;
      }
      return start;
    };
    for (std::size_t index = 0; index < scene.items.size();) {
      const auto& item = scene.items[index];
      if (item.artboard_owner != board.id) {
        ++index;
        continue;
      }
      if (item.continuous_blend_owner) {
        std::size_t end = index + 1;
        while (end < scene.items.size() &&
               scene.items[end].artboard_owner == board.id &&
               scene.items[end].continuous_blend_owner ==
                   item.continuous_blend_owner)
          ++end;
        if (draw_all_items || dirty_blends.contains(
                item.continuous_blend_owner->text()))
        {
          draw_blend_group(std::span<const core::DrawItem>{
              scene.items.data() + index, end - index});
          drawn_end = end;
        }
        index = end;
        continue;
      }
      if (draw_all_items || dirty_items.contains(index)) {
        transition_scopes(item);
        if (text_raster_cache && !seamless_copies && scene.quality != core::EvaluationQuality::final &&
            (!canvas_overlay || canvas_overlay->pencil_cleanup_originals.empty())) {
          if (!draw_all_items) {
            const auto start = population_start(index);
            const auto count = text_raster_cache->draw_solid_batch(canvas,
                std::span<const core::DrawItem>{scene.items}.subspan(start, std::min(scene.items.size(), start + 4096) - start),
                *board_inverse, device_scale, metrics, retained_artwork_input);
            if (count > index - start) {
              index = drawn_end = start + count;
              continue;
            }
            if (count) drawn_end = start + count;
          }
          const auto end = batch_end(index);
          if (const auto count = text_raster_cache->draw_solid_batch(canvas,
                  std::span<const core::DrawItem>{scene.items}.subspan(index, end - index),
                  *board_inverse, device_scale, metrics, retained_artwork_input)) {
            index = drawn_end = index + count;
            continue;
          }
        }
        if (allow_halftone_batch && !seamless_copies && item.halftone_mark) {
          const auto end = batch_end(index);
          if (const auto count = detail::draw_halftone_batch(canvas,
                  std::span<const core::DrawItem>{scene.items}.subspan(index, end-index),
                  *board_inverse, metrics)) {
            index = drawn_end = index + count;
            continue;
          }
        }
        draw_item(item, *board_inverse);
        drawn_end = index + 1;
      }
      ++index;
    }
