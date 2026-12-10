#include "pinch_viewport_handles.hpp"

namespace vecto::ui::windows {

std::array<core::Point, 3> pinch_handle_points(const core::BendIntent& bend) {
  const core::Point center{bend.radial_center.x * bend.width, bend.radial_center.y * bend.height};
  const double extent = std::min(bend.width, bend.height);
  const double radius = bend.radial_radius * extent;
  const double angle = (bend.radial_rotation - 90.0) * std::numbers::pi / 180.0;
  const double rotation_radius = radius + extent * 0.12;
  return {center, core::Point{center.x + radius, center.y},
      core::Point{center.x + rotation_radius * std::cos(angle), center.y + rotation_radius * std::sin(angle)}};
}

}  // namespace vecto::ui::windows
