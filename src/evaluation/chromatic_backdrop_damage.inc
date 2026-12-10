// A backdrop paint edit also changes an overlapping background-aware stage.
// Expand paint damage only; source geometry and unaffected evaluations stay cached.
if (dirty && !scene_.full_redraw) {
  const auto overlaps = [](Rect a, Rect b) {
    return !a.empty() && !b.empty() && a.x < b.x + b.width && b.x < a.x + a.width &&
        a.y < b.y + b.height && b.y < a.y + a.height;
  };
  bool affected = false, expanded;
  do {
    expanded = false;
    const auto include_backdrop_stage = [&](const auto& styles, Rect bounds, Rect local, const AffineTransform& world) {
      if (!reads_effect_backdrop(styles)) return;
      auto sample=bounds;
      for (const auto& style:styles) for (const auto& effect:style.effects)
        if (effect_reads_backdrop(effect))
          sample=united(sample,transformed_bounds(effect_backdrop_sampling_bounds(effect,local),world));
      if (!overlaps(*dirty,sample)) return;
      affected = true;
      const auto next = united(*dirty, bounds);
      if (next != *dirty) { dirty = next; expanded = true; }
    };
    for (const auto& item : scene_.items.view()) include_backdrop_stage(item.style_program,item.visual_bounds,item.local_bounds,item.world_matrix);
    for (const auto& scope : scene_.paint_scopes) include_backdrop_stage(scope.filters,scope.visual_bounds,scope.input_bounds,{});
  } while (expanded);
  if (affected && !scene_.dirty_item_indices.empty()) {
    scene_.dirty_item_indices.clear();
    for (std::size_t i = 0; i < scene_.items.size(); ++i)
      if (overlaps(*dirty, scene_.items.view()[i].visual_bounds)) scene_.dirty_item_indices.push_back(i);
  }
}
