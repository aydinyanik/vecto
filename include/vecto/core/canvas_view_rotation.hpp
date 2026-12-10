#pragma once

#include "vecto/core/document_value_types.hpp"

#include <cstdint>

namespace vecto::core {

// Display-only rotation and mirror of the 2D canvas view about the viewport
// center (docs/workflows/application-ui.md, "Canvas transforms and widgets").
// Navigation state like CanvasCamera: never saved, undone or animated.
struct CanvasViewRotation final {
  double degrees{};  // clockwise on screen, normalized to [0, 360)
  bool flip{};       // mirrored horizontally on screen, applied before rotating
  [[nodiscard]] bool identity() const noexcept { return degrees == 0.0 && !flip; }
  friend bool operator==(const CanvasViewRotation&, const CanvasViewRotation&) = default;
};

// Wraps any finite angle into [0, 360); values within 1e-9 of a whole turn are 0.
[[nodiscard]] double normalized_view_degrees(double degrees) noexcept;

// Maps between the unrotated view (what the renderer draws) and the screen:
//   screen = pivot + R * F * (unrotated - pivot)
// with R the clockwise screen rotation and F the optional horizontal mirror.
// Both spaces are in the same units (logical or physical pixels) as `pivot`.
struct ViewOrientation final {
  double cos{1.0};
  double sin{};
  bool flip{};
  Point pivot{};

  [[nodiscard]] bool identity() const noexcept { return cos == 1.0 && sin == 0.0 && !flip; }
  [[nodiscard]] Point to_screen(Point unrotated) const noexcept;
  [[nodiscard]] Point from_screen(Point screen) const noexcept;
  // Directions and deltas: no pivot.
  [[nodiscard]] Point vector_to_screen(Point unrotated) const noexcept;
  [[nodiscard]] Point vector_from_screen(Point screen) const noexcept;
};

[[nodiscard]] ViewOrientation make_view_orientation(CanvasViewRotation rotation,
                                                    Point pivot) noexcept;

// Screen-space angle (radians, clockwise in y-down screen space) of a direction
// given in the unrotated view, and the reverse. Pen azimuth and other on-screen
// angles convert to document angles through the reverse.
[[nodiscard]] double view_angle_to_screen(CanvasViewRotation rotation, double radians) noexcept;
[[nodiscard]] double screen_angle_to_view(CanvasViewRotation rotation, double radians) noexcept;

// Whole device pixels added on each side of a `width` x `height` viewport so the
// unrotated working image still covers every screen pixel after rotation. Zero
// for the identity, a flip and 180 degrees. Includes one pixel of filtering apron
// for angles that are not a multiple of 90 degrees.
struct ViewportMargin final {
  std::uint32_t x{};
  std::uint32_t y{};
  friend bool operator==(ViewportMargin, ViewportMargin) = default;
};
[[nodiscard]] ViewportMargin rotated_viewport_margin(CanvasViewRotation rotation,
                                                     std::uint32_t width,
                                                     std::uint32_t height) noexcept;

// The largest working extent any rotation of this viewport needs, so a rotate
// gesture never reallocates the working image on every angle change.
[[nodiscard]] ViewportMargin worst_case_viewport_margin(std::uint32_t width,
                                                        std::uint32_t height) noexcept;

}  // namespace vecto::core
