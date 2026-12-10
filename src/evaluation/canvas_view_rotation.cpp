#include "vecto/core/canvas_view_rotation.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {

constexpr double kDegreesToRadians = std::numbers::pi / 180.0;

// Exact values at the quarter turns, so 90/180/270 degree views map pixel
// centers onto pixel centers without rounding drift.
void quarter_exact_cos_sin(double degrees, double& cos, double& sin) noexcept {
  if (degrees == 0.0) {
    cos = 1.0;
    sin = 0.0;
  } else if (degrees == 90.0) {
    cos = 0.0;
    sin = 1.0;
  } else if (degrees == 180.0) {
    cos = -1.0;
    sin = 0.0;
  } else if (degrees == 270.0) {
    cos = 0.0;
    sin = -1.0;
  } else {
    cos = std::cos(degrees * kDegreesToRadians);
    sin = std::sin(degrees * kDegreesToRadians);
  }
}

bool quarter_turn(double degrees) noexcept {
  return degrees == 0.0 || degrees == 90.0 || degrees == 180.0 || degrees == 270.0;
}

std::uint32_t side_margin(double covered, std::uint32_t extent, bool apron) noexcept {
  const double missing = std::max(0.0, std::ceil(covered - 1.0e-6) - extent);
  return static_cast<std::uint32_t>(std::ceil(missing * 0.5)) + (apron ? 1U : 0U);
}

}  // namespace

double normalized_view_degrees(double degrees) noexcept {
  if (!std::isfinite(degrees)) return 0.0;
  double wrapped = std::fmod(degrees, 360.0);
  if (wrapped < 0.0) wrapped += 360.0;
  if (wrapped < 1.0e-9 || 360.0 - wrapped < 1.0e-9) return 0.0;
  return wrapped;
}

Point ViewOrientation::vector_to_screen(Point unrotated) const noexcept {
  const double x = flip ? -unrotated.x : unrotated.x;
  return {cos * x - sin * unrotated.y, sin * x + cos * unrotated.y};
}

Point ViewOrientation::vector_from_screen(Point screen) const noexcept {
  const double x = cos * screen.x + sin * screen.y;
  const double y = -sin * screen.x + cos * screen.y;
  return {flip ? -x : x, y};
}

Point ViewOrientation::to_screen(Point unrotated) const noexcept {
  if (identity()) return unrotated;
  const auto turned = vector_to_screen({unrotated.x - pivot.x, unrotated.y - pivot.y});
  return {pivot.x + turned.x, pivot.y + turned.y};
}

Point ViewOrientation::from_screen(Point screen) const noexcept {
  if (identity()) return screen;
  const auto turned = vector_from_screen({screen.x - pivot.x, screen.y - pivot.y});
  return {pivot.x + turned.x, pivot.y + turned.y};
}

ViewOrientation make_view_orientation(CanvasViewRotation rotation, Point pivot) noexcept {
  ViewOrientation orientation;
  quarter_exact_cos_sin(normalized_view_degrees(rotation.degrees), orientation.cos,
                        orientation.sin);
  orientation.flip = rotation.flip;
  orientation.pivot = pivot;
  return orientation;
}

double view_angle_to_screen(CanvasViewRotation rotation, double radians) noexcept {
  const double mirrored = rotation.flip ? std::numbers::pi - radians : radians;
  return mirrored + normalized_view_degrees(rotation.degrees) * kDegreesToRadians;
}

double screen_angle_to_view(CanvasViewRotation rotation, double radians) noexcept {
  const double unturned = radians - normalized_view_degrees(rotation.degrees) * kDegreesToRadians;
  return rotation.flip ? std::numbers::pi - unturned : unturned;
}

ViewportMargin rotated_viewport_margin(CanvasViewRotation rotation, std::uint32_t width,
                                       std::uint32_t height) noexcept {
  const double degrees = normalized_view_degrees(rotation.degrees);
  if (degrees == 0.0 || degrees == 180.0) return {};
  double cos = 1.0;
  double sin = 0.0;
  quarter_exact_cos_sin(degrees, cos, sin);
  // The screen viewport, turned back into the unrotated view, must fit inside
  // the working extent: its bounding box sets the size.
  const double covered_x = width * std::abs(cos) + height * std::abs(sin);
  const double covered_y = width * std::abs(sin) + height * std::abs(cos);
  const bool apron = !quarter_turn(degrees);
  return {side_margin(covered_x, width, apron), side_margin(covered_y, height, apron)};
}

ViewportMargin worst_case_viewport_margin(std::uint32_t width, std::uint32_t height) noexcept {
  // The bounding box of a w x h rectangle turned by t is largest along x at
  // tan(t) = h / w, where it equals the diagonal; the same holds for y.
  const double diagonal = std::hypot(static_cast<double>(width), static_cast<double>(height));
  return {side_margin(diagonal, width, true), side_margin(diagonal, height, true)};
}

}  // namespace vecto::core
