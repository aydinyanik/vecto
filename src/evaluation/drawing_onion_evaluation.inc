    // Onion skin (editor display only): neighbouring drawings of each visible
    // Drawing Layer, then pinned drawings, served by the per-drawing subtree
    // cache so held frames and strokes on the exposed drawing do not re-evaluate them.
    // On an in-between of the open Tween bar's layer, its ghosts are key cels A and B,
    // and the scene carries the tween's match lines.
    if (!capture_root && !capture_scene &&
        (onion_.query.before + onion_.query.after > 0 || !onion_.pinned.empty() || !onion_.tween_layer.empty())) {
      const auto scope_count = next.paint_scopes.size();
      const auto reach = std::max(onion_.query.before, onion_.query.after) + 1;
      for (const auto& group : document.groups()) {
        const bool tween_bar = group.id == onion_.tween_layer;
        if (!group.drawing_sheet || !(group.drawing_sheet->onion || tween_bar) || !group.enabled ||
            !document.effective_visibility(group.id)) continue;
        const auto* board = document.owning_artboard(group.id);
        const auto world = document.world_matrix(group.id);
        if (!board || board->id != artboard.id || !world) continue;
        auto ghosts = group.drawing_sheet->onion ? onion_drawings(*group.drawing_sheet, trim_frame_, onion_.query)
                                                 : std::vector<std::pair<Uuid, std::int32_t>>{};
        const auto shown = shown_drawing(*group.drawing_sheet, trim_frame_);
        if (const auto tween = tween_bar ? drawing_tween_at(*group.drawing_sheet, trim_frame_) : std::nullopt) {
          ghosts = {{tween->from, -1}, {tween->to, 1}};
          next.tween_match_lines = drawing_tween_match_lines(document, *group.drawing_sheet, trim_frame_, *world,
              [&](const Uuid& id) { return evaluate_node(id, *world, {}, false, true, false, true); }, morph_cache_, update);
        }
        // Pins of this layer (distance 0) that are neither exposed nor already a neighbour.
        for (const auto& pin : onion_.pinned)
          if (pin != shown && std::ranges::none_of(ghosts, [&](const auto& g) { return g.first == pin; }))
            ghosts.emplace_back(pin, 0);
        for (const auto& [drawing, distance] : ghosts) {
          if (document.parent_of(drawing) != group.id) continue;
          auto branch = evaluate_node(drawing, *world, {}, false, true, false, true);
          if (branch.items.empty()) continue;
          apply_scan_cleanup(document, *group.drawing_sheet, branch.items);
          const bool previous = distance < 0, pinned = distance == 0;
          const double opacity = pinned ? onion_.pinned_opacity
              : (previous ? onion_.before_opacity : onion_.after_opacity) * (1.0 - double(std::abs(distance) - 1) / double(reach));
          const auto trace = std::ranges::find(onion_trace_, drawing, &std::pair<Uuid, AffineTransform>::first);
          next.onion_ghosts.push_back({std::move(branch.items).take(), previous, opacity,
              pinned ? onion_.pinned_tint : previous ? onion_.before_tint : onion_.after_tint, drawing, pinned,
              trace == onion_trace_.end() ? AffineTransform{} : trace->second});
        }
      }
      next.paint_scopes.erase(next.paint_scopes.begin() + std::ptrdiff_t(scope_count), next.paint_scopes.end());
    }
