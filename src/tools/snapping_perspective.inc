std::optional<SnapResult> SnappingService::snap_on_plane(const SnapQuery& input) const {
  const auto& forward = *input.plane_to_world;
  const auto backward = forward.inverted();
  const auto local = backward ? backward->map(input.moving_world) : std::nullopt;
  if (!local || !forward.in_front(*local) || !is_finite(input.world_to_view_scale) ||
      input.world_to_view_scale <= 0.0) return std::nullopt;
  SnapQuery query = input;
  query.plane_to_world.reset();
  query.enabled_classes &= ~snap_grid;
  query.enabled_classes &= ~(snap_equal_spacing | snap_padding);
  query.angle_constraint = AngleConstraint::none;
  Point source = *local;
  std::optional<SnapResult> constrained;
  if (input.angle_constraint != AngleConstraint::none && input.gesture_origin_world) {
    const auto origin = backward->map(*input.gesture_origin_world);
    if (!origin || !forward.in_front(*origin)) return std::nullopt;
    const Point delta = sub(source, *origin);
    const double step = input.angle_constraint == AngleConstraint::degrees_90 ? 90.0 :
        input.angle_constraint == AngleConstraint::degrees_15 ? 15.0 :
        normalized_snap_preferences(SnapPreferences{
            .angle_increment_degrees = input.angle_increment_degrees}).angle_increment_degrees;
    const double angle = std::round(std::atan2(delta.y, delta.x) / (step * std::numbers::pi / 180.0)) *
        (step * std::numbers::pi / 180.0);
    source = add(*origin, {length(delta) * std::cos(angle), length(delta) * std::sin(angle)});
    const auto world = forward.map(source);
    if (!world || !forward.in_front(source)) return std::nullopt;
    query.moving_world = *world;
    constrained = SnapResult{input.moving_world, *world, source, SnapClass::angle_constraint,
        {}, distance(*world, input.moving_world) * input.world_to_view_scale, {},
        {{SnapOverlayPrimitive::Kind::line, *input.gesture_origin_world, *world, "Plane angle"}}};
  }
  auto result = snap(query);
#include "snapping_perspective_spacing.inc"
  // Search a constant-size neighborhood in design units, never enumerate a grid.
  if ((input.enabled_classes & snap_grid) && is_finite(input.grid_size) &&
      input.grid_size >= 1.0 && input.grid_size <= 10'000.0) {
    const Point nearest{std::round(source.x / input.grid_size) * input.grid_size,
                        std::round(source.y / input.grid_size) * input.grid_size};
    for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) {
      const Point p{nearest.x + x * input.grid_size, nearest.y + y * input.grid_size};
      const auto world = forward.map(p);
      if (!world || !forward.in_front(p)) continue;
      const double pixels = distance(query.moving_world, *world) * input.world_to_view_scale;
      if (pixels <= kSnapToleranceLogicalPixels && (!result || pixels < result->distance_view_pixels))
        result = SnapResult{input.moving_world, *world, p, SnapClass::grid, {}, pixels, {},
             {{SnapOverlayPrimitive::Kind::point, *world, {}, "Plane grid"}}};
    }
    if (!result) for (unsigned axis = 0; axis < 2; ++axis) {
      const Point a = axis == 0 ? Point{nearest.x, source.y} : Point{source.x, nearest.y};
      const Point b = axis == 0 ? Point{a.x, a.y + input.grid_size} : Point{a.x + input.grid_size, a.y};
      const auto wa = forward.map(a), wb = forward.map(b);
      if (!wa || !wb) continue;
      const auto d = sub(*wb, *wa);
      const auto denominator = d.x * d.x + d.y * d.y;
      if (denominator < 1e-20) continue;
      const auto offset = sub(query.moving_world, *wa);
      const auto t = (offset.x * d.x + offset.y * d.y) / denominator;
      const Point world{wa->x + t * d.x, wa->y + t * d.y};
      const double pixels = distance(query.moving_world, world) * input.world_to_view_scale;
      const auto candidate = backward->map(world);
      if (candidate && forward.in_front(*candidate) && pixels <= kSnapToleranceLogicalPixels &&
          (!result || pixels < result->distance_view_pixels))
        result = SnapResult{input.moving_world, world, *candidate, SnapClass::grid, {}, pixels, {},
            {{SnapOverlayPrimitive::Kind::line, *wa, *wb, "Plane grid line"}}};
    }
  }
  if (!result) return constrained;
  const auto snapped = backward->map(result->snapped_world);
  if (!snapped || !forward.in_front(*snapped)) return constrained;
  if (constrained && input.gesture_origin_world) {
    const auto origin = backward->map(*input.gesture_origin_world);
    const auto direction = sub(source, *origin);
    const auto candidate = sub(*snapped, *origin);
    if (std::abs(direction.x * candidate.y - direction.y * candidate.x) >
        1e-7 * std::max(1.0, length(direction))) return constrained;
  }
  result->input_world = input.moving_world;
  result->snapped_local = *snapped;
  if (input.plane && planes_.contains(input.plane->text())) {
    const auto& active = planes_.at(input.plane->text());
    result->spatial_point = active.spatial_point(*snapped);
    result->perspective_relation = PerspectiveSnapRelation::same_plane;
    if (result->source) if (const auto found = source_planes_.find(result->source->text());
        found != source_planes_.end() && found->second != *input.plane && planes_.contains(found->second.text())) {
      const auto& target = planes_.at(found->second.text());
      const auto target_point = target.world_to_plane.map(result->snapped_world);
      double separation = std::numeric_limits<double>::infinity();
      if (target_point && target.grid == active.grid) {
        separation = 0.0;
        const auto spatial = target.spatial_point(*target_point);
        for (unsigned i = 0; i < 3; ++i)
          separation = std::max(separation, std::abs(spatial[i] - (*result->spatial_point)[i]));
      }
      const bool joined = separation <= 1e-6;
      result->perspective_relation = joined ? PerspectiveSnapRelation::shared_spatial_point :
          PerspectiveSnapRelation::visual_alignment;
      for (auto& overlay : result->overlays)
        overlay.label = joined ? "Shared corner / edge" : "Visual alignment";
    }
  }
  return result;
}
