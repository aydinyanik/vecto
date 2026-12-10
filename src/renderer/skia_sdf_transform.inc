bool same_sdf_distance_geometry(const core::FillMaterialIntent& left,
                                const core::FillMaterialIntent& right) noexcept {
  return left.sdf_source == right.sdf_source &&
      left.sdf_offset == right.sdf_offset &&
      left.sdf_rotation == right.sdf_rotation &&
      left.sdf_scale == right.sdf_scale && left.sdf_pivot == right.sdf_pivot &&
      left.sdf_pivot_offset == right.sdf_pivot_offset &&
      left.sdf_scale_mode == right.sdf_scale_mode;
}

core::Rect segment_bounds(const std::vector<DistanceSegment>& segments) noexcept {
  if (segments.empty()) return {};
  double left = segments.front().first.x, right = left;
  double top = segments.front().first.y, bottom = top;
  for (const auto& segment : segments) {
    for (const auto point : {segment.first, segment.last}) {
      left = std::min(left, point.x); right = std::max(right, point.x);
      top = std::min(top, point.y); bottom = std::max(bottom, point.y);
    }
  }
  return {left, top, right - left, bottom - top};
}

core::AffineTransform sdf_authored_transform(
    const core::FillMaterialIntent& material, core::Rect source_bounds,
    core::Rect fill_bounds) noexcept {
  core::Point pivot = material.sdf_pivot == core::SdfPivotMode::fill_center
      ? core::Point{fill_bounds.x + fill_bounds.width * 0.5,
                    fill_bounds.y + fill_bounds.height * 0.5}
      : core::Point{source_bounds.x + source_bounds.width * 0.5,
                    source_bounds.y + source_bounds.height * 0.5};
  pivot.x += material.sdf_pivot_offset.x;
  pivot.y += material.sdf_pivot_offset.y;
  const double radians = material.sdf_rotation * std::numbers::pi / 180.0;
  const double cosine = std::cos(radians), sine = std::sin(radians);
  const double a = cosine * material.sdf_scale.x;
  const double b = sine * material.sdf_scale.x;
  const double c = -sine * material.sdf_scale.y;
  const double d = cosine * material.sdf_scale.y;
  return {a, b, c, d,
      pivot.x + material.sdf_offset.x - a * pivot.x - c * pivot.y,
      pivot.y + material.sdf_offset.y - b * pivot.x - d * pivot.y};
}
