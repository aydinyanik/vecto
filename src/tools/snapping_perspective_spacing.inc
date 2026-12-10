if (input.plane && (input.enabled_classes & (snap_equal_spacing | snap_padding))) {
  const auto found = plane_bounds_.find(input.plane->text());
  if (found != plane_bounds_.end()) {
    SnapQuery spacing = query;
    spacing.moving_world = source;
    spacing.world_to_target_local = AffineTransform{};
    spacing.enabled_classes = input.enabled_classes & (snap_equal_spacing | snap_padding);
    spacing.moving_bounds_world = input.moving_bounds_plane;
    spacing.direction_world.reset(); spacing.gesture_origin_world.reset();
    if (!spacing.moving_bounds_world && input.gesture_origin_world) {
      const auto origin = backward->map(*input.gesture_origin_world);
      if (origin) for (const auto& candidate : found->second)
        if (excluded(input.excluded_sources, candidate.owner)) {
          auto r = candidate.bounds;
          r.x += source.x - origin->x; r.y += source.y - origin->y;
          spacing.moving_bounds_world = spacing.moving_bounds_world
              ? united_nonempty(*spacing.moving_bounds_world, r) : r;
        }
    }
    auto candidate = snap_candidates(spacing, found->second, &forward);
    if (candidate && (!result || candidate->distance_view_pixels < result->distance_view_pixels)) {
      const auto world = forward.map(candidate->snapped_world);
      bool valid = world.has_value();
      for (auto& overlay : candidate->overlays) {
        const auto a = forward.map(overlay.first), b = forward.map(overlay.second);
        if (!a || !b) { valid = false; break; }
        overlay.first = *a; overlay.second = *b;
        overlay.label = candidate->target_class == SnapClass::padding ? "Plane padding" : "Plane spacing";
      }
      if (valid) { candidate->snapped_world = *world; result = std::move(candidate); }
    }
  }
}
