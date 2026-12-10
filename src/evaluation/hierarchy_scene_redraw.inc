// Rebuild-scene tail: retained composition damage, independent of geometry caches.
const bool backgrounds_changed = next.artboards.size()!=scene_.artboards.size() ||
    !std::equal(next.artboards.begin(),next.artboards.end(),scene_.artboards.begin(),
        [](const auto& a,const auto& b) { return a.color==b.color && a.seamless==b.seamless &&
            a.material_output_size==b.material_output_size &&
            a.material_preview_size==b.material_preview_size && a.material==b.material; });
// A seamless board draws wrapped copies away from the edited item: repaint it whole.
const bool seamless_boards = std::ranges::any_of(next.artboards,
    [](const auto& board) { return board.seamless != ArtboardSeamless::off; });
// Erase and recomposite retained pixels when changing the backdrop, including
// opaque-to-transparent transitions. All canonical geometry remains reusable.
// Onion ghosts sit beneath every item; any change repaints the boards.
const bool onions_changed = !std::ranges::equal(next.onion_ghosts, scene_.onion_ghosts,
    [](const OnionGhost& a, const OnionGhost& b) {
      return a.previous == b.previous && a.opacity == b.opacity && a.tint == b.tint && a.drawing == b.drawing && a.trace == b.trace &&
             std::ranges::equal(a.items, b.items, same_draw_item);
    });
if (!structural && !backgrounds_changed && !onions_changed && !seamless_boards &&
    next.items.size() == scene_.items.size()) {
  next.full_redraw = false;
  for (std::size_t index = 0; index < next.items.size(); ++index) {
    if (same_draw_item(scene_.items.view()[index], next.items[index])) continue;
    dirty = dirty ? united(*dirty, united(scene_.items.view()[index].visual_bounds,
                                          next.items[index].visual_bounds))
                  : united(scene_.items.view()[index].visual_bounds,
                           next.items[index].visual_bounds);
    next.dirty_item_indices.push_back(index);
    update.dirty_region_candidates += 2;
    ++update.draw_updates;
  }
} else {
  next.full_redraw = true;
  dirty = next.artboard_bounds;
  update.dirty_region_candidates = next.items.size() + next.artboards.size();
  update.draw_updates += next.items.size();
}
// Filter inputs are always rendered completely into their tight surfaces. The
// retained destination clip includes old/new output and expanding outer scopes.
const bool paint_scopes_changed = next.paint_scopes != scene_.paint_scopes;
paint_scopes_changed_ = paint_scopes_changed;
if (paint_scopes_changed || dirty) {
  bool expanded;
  do {
    expanded = false;
    const auto include = [&](const auto& scopes) {
      for (const auto& scope : scopes) {
        if (!scope.filter_layer && !scope.pattern) continue;
        const auto& bounds = scope.visual_bounds;
        const bool changed = paint_scopes_changed;
        const bool intersects = dirty && bounds.x < dirty->x + dirty->width &&
            dirty->x < bounds.x + bounds.width && bounds.y < dirty->y + dirty->height &&
            dirty->y < bounds.y + bounds.height;
        if (!changed && !intersects) continue;
        const auto combined = dirty ? united(*dirty, bounds) : bounds;
        if (!dirty || *dirty != combined) { dirty = combined; expanded = true; }
      }
    };
    include(scene_.paint_scopes); include(next.paint_scopes);
  } while (expanded);
}
// A changed child inside an isolated object/group must redraw every sibling
// participating in that offscreen composite. Drawing only the changed child
// would replace the cached group result with an incomplete layer.
if (!next.full_redraw && !next.dirty_item_indices.empty()) {
  std::unordered_set<Uuid> dirty_scopes;
  for (const auto index : next.dirty_item_indices) {
    if (index >= next.items.size()) continue;
    for (const auto& scope : next.items[index].composite_scopes)
      dirty_scopes.insert(scope.object);
    for (const auto& scope : scene_.items.view()[index].composite_scopes)
      dirty_scopes.insert(scope.object);
  }
  if (!dirty_scopes.empty()) {
    std::unordered_set<std::size_t> dirty_indices(
        next.dirty_item_indices.begin(), next.dirty_item_indices.end());
    for (std::size_t index = 0; index < next.items.size(); ++index) {
      if (dirty_indices.contains(index)) continue;
      const bool shares_scope = std::ranges::any_of(
          next.items[index].composite_scopes,
          [&](const ObjectCompositeScope& scope) {
            return dirty_scopes.contains(scope.object);
          });
      if (!shares_scope) continue;
      next.dirty_item_indices.push_back(index);
      dirty_indices.insert(index);
      dirty = dirty ? united(*dirty, united(scene_.items.view()[index].visual_bounds,
                                            next.items[index].visual_bounds))
                    : united(scene_.items.view()[index].visual_bounds,
                             next.items[index].visual_bounds);
      update.dirty_region_candidates += 2;
      ++update.draw_updates;
    }
  }
}
