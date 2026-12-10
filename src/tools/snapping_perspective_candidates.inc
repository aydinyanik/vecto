// Rebuilt once with the ordinary snap snapshot. Coordinates remain in each plane's
// stable source space; only candidate capture is measured after projection.
for (const auto& group : document.groups()) {
  if (!group.perspective || group.perspective->role != PerspectiveRole::plane ||
      !document.effective_visibility(group.id)) continue;
  const auto mapping = perspective_plane_mapping(document, group.id);
  if (!mapping || std::ranges::find(scene.stale_perspective_grids, mapping->grid) !=
      scene.stale_perspective_grids.end()) continue;
  planes_.emplace(group.id.text(), *mapping);
  source_planes_[group.id.text()] = group.id;
  std::vector<Point> positions{{}};
  if (mapping->face_bounds) {
    const auto r = *mapping->face_bounds;
    positions = {{r.x,r.y}, {r.x+r.width,r.y}, {r.x+r.width,r.y+r.height}, {r.x,r.y+r.height}};
  }
  for (const auto p : positions) if (mapping->plane_to_world.in_front(p))
    if (const auto world = mapping->plane_to_world.map(p))
      points_.push_back({*world, SnapClass::curve_anchor, group.id, group.id, ordinal++});
}
for (const auto& item : scene.items) {
  const auto id = item.source.text().empty() ? item.owner : item.source;
  const auto plane = perspective_ancestor(document, id, PerspectiveRole::plane);
  if (!plane || !planes_.contains(plane->text()) || !item.perspective_source_item) continue;
  source_planes_[id.text()] = *plane;
  const auto parent = document.world_matrix(*plane);
  const auto inv = parent ? inverse(*parent) : std::nullopt;
  if (!inv) continue;
  const auto& source = *item.perspective_source_item;
  const auto bounds = transformed_bounds(source.local_bounds, compose(*inv, source.world_matrix));
  auto& candidates = plane_bounds_[plane->text()];
  const auto found = std::ranges::find(candidates, id, &BoundsCandidate::owner);
  if (found == candidates.end()) candidates.push_back({bounds, id});
  else found->bounds = united_nonempty(found->bounds, bounds);
}
