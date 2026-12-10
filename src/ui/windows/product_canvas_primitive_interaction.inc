namespace vecto::ui::windows {
namespace {

core::Point primitive_polar(double radius, double degrees) noexcept {
  const double radians = degrees * std::numbers::pi / 180.0;
  return {radius * std::cos(radians), radius * std::sin(radians)};
}

double primitive_angle(core::Point point) noexcept {
  return std::atan2(point.y, point.x) * 180.0 / std::numbers::pi;
}

double unwrap_primitive_angle(double angle, double reference) noexcept {
  return reference + std::remainder(angle - reference, 360.0);
}

core::Point primitive_rounding_handle(core::Point vertex, core::Point previous,
                                      core::Point next, double radius) noexcept {
  const core::Point previous_ray{previous.x - vertex.x, previous.y - vertex.y};
  const core::Point next_ray{next.x - vertex.x, next.y - vertex.y};
  const double previous_length = std::hypot(previous_ray.x, previous_ray.y);
  const double next_length = std::hypot(next_ray.x, next_ray.y);
  if (radius <= 0.0 || previous_length <= 1.0e-12 || next_length <= 1.0e-12)
    return vertex;
  const core::Point a{previous_ray.x / previous_length,
                      previous_ray.y / previous_length};
  const core::Point b{next_ray.x / next_length, next_ray.y / next_length};
  const double theta = std::acos(std::clamp(a.x * b.x + a.y * b.y, -1.0, 1.0));
  const double tangent = std::tan(theta * 0.5);
  if (!std::isfinite(tangent) || tangent <= 1.0e-12) return vertex;
  const double distance = std::min(radius / tangent,
      std::min(previous_length, next_length) * 0.499999);
  return {vertex.x + a.x * distance, vertex.y + a.y * distance};
}

double primitive_rounding_value(core::Point vertex, core::Point previous,
                                core::Point next, core::Point sample) noexcept {
  const core::Point previous_ray{previous.x - vertex.x, previous.y - vertex.y};
  const core::Point next_ray{next.x - vertex.x, next.y - vertex.y};
  const double previous_length = std::hypot(previous_ray.x, previous_ray.y);
  const double next_length = std::hypot(next_ray.x, next_ray.y);
  if (previous_length <= 1.0e-12 || next_length <= 1.0e-12) return 0.0;
  const core::Point a{previous_ray.x / previous_length,
                      previous_ray.y / previous_length};
  const core::Point b{next_ray.x / next_length, next_ray.y / next_length};
  const double theta = std::acos(std::clamp(a.x * b.x + a.y * b.y, -1.0, 1.0));
  const double tangent = std::tan(theta * 0.5);
  if (!std::isfinite(tangent) || tangent <= 1.0e-12) return 0.0;
  // Radial distance keeps the sharp-corner zero handle easy to acquire: any
  // outward drag starts rounding, while the displayed tangent handle still
  // maps back to the exact authored radius.
  const double distance = std::clamp(
      std::hypot(sample.x - vertex.x, sample.y - vertex.y), 0.0,
      std::min(previous_length, next_length) * 0.499999);
  return distance * tangent;
}

}  // namespace















}  // namespace vecto::ui::windows
