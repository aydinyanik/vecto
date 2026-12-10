  // The flattened paint-only post-pass reuses geometry. Pattern members with
  // identical prior mapping can also share one refreshed base paint program.
  if (paint_only) {
    const DrawItem* pattern_paint{};
    EvaluatedAppearanceProgram previous_pattern_paint;
    // Objects whose graph geometry draws with a changed object's look (Source Look).
    std::vector<Uuid> source_look_carriers;
    for (auto& item : next.items) {
      // Generated particle paint already combines birth templates with current
      // appearance; resolving source intent here would expand/overwrite it.
      if (item.particle_instance || (item.generated_instance && document.find_blend(item.owner))) continue;
      const auto source = !item.source.text().empty() ? item.source : item.owner;
      // Geometry read from another object with Source Look draws with that object's fills and
      // strokes: its paint edit refreshes these items too.
      const bool source_look =
          (!item.graph_fill_appearance.empty() && changed.contains(item.graph_fill_appearance)) ||
          (!item.graph_stroke_appearance.empty() && changed.contains(item.graph_stroke_appearance));
      if (!changed.contains(source) && !changed.contains(item.owner) && !source_look) continue;
      if (source_look && std::ranges::find(source_look_carriers, source) == source_look_carriers.end())
        source_look_carriers.push_back(source);
      const auto* primitive = document.find_primitive(source);
      const bool grid_member = primitive && primitive->kind == PrimitiveKind::pattern_grid &&
          !item.generated_instance && item.style_program.empty() && item.appearance_layers.empty();
      if (grid_member && pattern_paint && pattern_paint->owner == item.owner &&
          pattern_paint->source == item.source && pattern_paint->local_bounds == item.local_bounds &&
          pattern_paint->world_matrix == item.world_matrix &&
          previous_pattern_paint.view().data() == item.appearance_program.view().data()) {
        item.appearance_program = pattern_paint->appearance_program;
        item.appearance_resolved = pattern_paint->appearance_resolved;
        update_appearance_visual_bounds(item);
        continue;
      }
      if (grid_member) previous_pattern_paint = item.appearance_program;
      // An Instance's items resolve paint through its override overlay (INSTANCE-002).
      std::vector<Uuid> rejected_overrides;
      const auto* overriding = item.source.text().empty() ? nullptr : document.find_instance(item.owner);
      std::optional<Document> override_document;
      if (overriding && !overriding->overrides.empty())
        override_document = instance_overlays_.get().walk_document(document, *overriding, rejected_overrides);
      apply_appearance_program(override_document ? *override_document : document, source, item, &nonfatal_warning);
      ++update.appearance_resolutions;
      pattern_paint = grid_member && item.style_program.empty() ? &item : nullptr;
    }
    // Updated paint is not written back into hierarchy snapshots. Drop changed
    // branches so a following source move cannot resurrect stale parameters.
    const auto drop_branch = [&](const Uuid& id) {
      std::optional<Uuid> cursor{id};
      while (cursor) {
        subtree_cache_.erase(*cursor);
        instance_overlays_.drop_replays(*cursor);
        cursor = document.parent_of(*cursor);
      }
    };
    for (const auto& id : changed) drop_branch(id);
    for (const auto& id : source_look_carriers) drop_branch(id);
  }
