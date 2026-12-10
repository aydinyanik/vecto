namespace vecto::ui::windows {
namespace {

struct StrokeWidthLocation final {
  std::size_t contour{};
  double u{};
  core::Point point{};
  core::Point tangent{1.0, 0.0};
  double distance_squared{std::numeric_limits<double>::max()};
};

StrokeWidthLocation nearest_width_location(
    const geometry::ArcLengthTable& table, core::Point local,
    std::optional<std::size_t> required_contour = std::nullopt) {
  StrokeWidthLocation best;
  for (std::size_t contour = 0; contour < table.contours.size(); ++contour) {
    if (required_contour && contour != *required_contour) continue;
    const auto& measured = table.contours[contour];
    if (measured.length <= 1.0e-9) continue;
    const std::size_t samples = std::clamp<std::size_t>(
        measured.segments.size() * 24U, 96U, 2048U);
    for (std::size_t index = 0; index <= samples; ++index) {
      const double u = static_cast<double>(index) / samples;
      const auto coordinate = geometry::path_coordinate_at(table, contour, u);
      const double dx = coordinate.point.x - local.x;
      const double dy = coordinate.point.y - local.y;
      const double distance_squared = dx * dx + dy * dy;
      if (distance_squared >= best.distance_squared) continue;
      best = {contour, u, coordinate.point,
              geometry::path_tangent_at(table, contour, u), distance_squared};
    }
  }
  return best;
}

double pressure_at(const std::vector<core::PathPressureKnot>& profile,
                   double u) noexcept {
  if (profile.empty()) return 1.0;
  if (u <= profile.front().position) return profile.front().pressure;
  for (std::size_t index = 1; index < profile.size(); ++index) {
    if (u > profile[index].position) continue;
    const auto& a = profile[index - 1];
    const auto& b = profile[index];
    const double span = b.position - a.position;
    return span <= 1.0e-12 ? b.pressure
        : a.pressure + (b.pressure - a.pressure) *
              ((u - a.position) / span);
  }
  return profile.back().pressure;
}

const std::vector<core::PathPressureKnot>* stroke_width_pressure_profile(
    const core::DrawItem& draw, const core::AppearanceEntrySelection& selection) {
  for (const auto& entry : draw.appearance_program)
    if (entry.entry == selection.entry) return &entry.source_pressure_profile;
  for (const auto& style : draw.style_program)
    for (const auto& entry : style.entries)
      if (entry.entry == selection.entry) return &entry.source_pressure_profile;
  return nullptr;
}

}  // namespace

















}  // namespace vecto::ui::windows
