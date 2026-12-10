// Resize spacing/padding are measured in the active plane's stable source units.
if (handle_plane_inverse_ && editor_.session.selection().primary) {
  const auto& doc = editor_.session.displayed_document();
  const auto owner = *editor_.session.selection().primary;
  const auto plane = core::perspective_ancestor(doc, owner, core::PerspectiveRole::plane);
  const auto mapping = plane ? core::perspective_plane_mapping(doc, *plane) : std::nullopt;
  const auto parent = plane ? doc.world_matrix(*plane) : std::nullopt;
  const auto inverse_parent = parent ? core::inverse(*parent) : std::nullopt;
  const auto object = core::inverse(handle_start_world_inverse_);
  if (!mapping || !inverse_parent || !object) return std::nullopt;
  const auto relative = core::compose(*inverse_parent, *object);
  if (std::abs(relative.b) > 1e-9 || std::abs(relative.c) > 1e-9) return std::nullopt;
  const auto point = mapping->world_to_plane.map(sample_world);
  if (!point) return std::nullopt;
  const bool west = handle == TransformHandle::west || handle == TransformHandle::north_west || handle == TransformHandle::south_west;
  const bool east = handle == TransformHandle::east || handle == TransformHandle::north_east || handle == TransformHandle::south_east;
  const bool north = handle == TransformHandle::north || handle == TransformHandle::north_west || handle == TransformHandle::north_east;
  const bool south = handle == TransformHandle::south || handle == TransformHandle::south_west || handle == TransformHandle::south_east;
  const bool min_x = (west && relative.a >= 0) || (east && relative.a < 0);
  const bool min_y = (north && relative.d >= 0) || (south && relative.d < 0);
  auto bounds = core::transformed_bounds(handle_start_bounds_, relative);
  if (west || east) {
    if (min_x) { bounds.width += bounds.x - point->x; bounds.x = point->x; }
    else bounds.width = point->x - bounds.x;
  }
  if (north || south) {
    if (min_y) { bounds.height += bounds.y - point->y; bounds.y = point->y; }
    else bounds.height = point->y - bounds.y;
  }
  if (bounds.width <= 0 || bounds.height <= 0) return std::nullopt;
  std::optional<core::SnapResult> result;
  auto snapped = *point;
  for (unsigned axis = 0; axis < 2; ++axis) {
    if (axis == 0 ? !(west || east) : !(north || south)) continue;
    core::SnapQuery query;
    query.moving_world = sample_world; query.moving_bounds_plane = bounds;
    query.world_to_view_scale = handle_start_projection_.scale; query.toolkit_scale = devicePixelRatioF();
    query.enabled_classes = (snap_preferences_.object_spacing ? core::snap_equal_spacing : 0) |
                            (snap_preferences_.padding ? core::snap_padding : 0) |
                            (snap_preferences_.grid ? core::snap_grid : 0);
    query.equal_spacing_axis = axis == 0 ? core::SnapAxis::horizontal : core::SnapAxis::vertical;
    query.equal_spacing_resize_edge = (axis == 0 ? min_x : min_y)
        ? core::SnapResizeEdge::minimum : core::SnapResizeEdge::maximum;
    query.excluded_sources = {owner};
    const auto candidate = perspective_snap(query);
    if (!candidate) continue;
    if (axis == 0) snapped.x = candidate->snapped_local.x; else snapped.y = candidate->snapped_local.y;
    if (!result) result = candidate;
    else result->overlays.insert(result->overlays.end(), candidate->overlays.begin(), candidate->overlays.end());
  }
  if (result) {
    const auto world = mapping->plane_to_world.map(snapped);
    if (!world) return std::nullopt;
    result->snapped_world = *world; result->snapped_local = snapped;
    result->distance_view_pixels = std::hypot(world->x - sample_world.x, world->y - sample_world.y) * handle_start_projection_.scale;
  }
  return result;
}
