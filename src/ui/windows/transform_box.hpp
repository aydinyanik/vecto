#pragma once
// The Move tool's transform box applied to a Transform FX or a Transform node: the box around
// the transformed artwork, its pivot and its rotate handle, and the Position, Rotation, Scale
// and Pivot values a drag of each part gives. Both map owner-local artwork the same way:
// out = R(rotation) * S(scale) * (in - pivot) + pivot + position, where pivot is the pivot
// origin plus Pivot X/Y.

#include "vecto/core/document_value_types.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace vecto::ui::windows {

struct TransformBoxValues final {
  double position_x{}, position_y{};
  double rotation{};  // degrees
  double scale_x{1}, scale_y{1};
  double pivot_x{}, pivot_y{};
  bool uniform_scale{true};  // Scale Y follows Scale X
  friend bool operator==(const TransformBoxValues&, const TransformBoxValues&) = default;
};

struct TransformBox final {
  core::Rect bounds;         // the incoming artwork, owner-local
  core::Point pivot_origin;  // the point Pivot X/Y offsets from, owner-local
  TransformBoxValues values;
};

// In the order of the Move tool's box handles (north_west ... pivot), then the box's inside.
enum class TransformBoxPart : std::uint8_t {
  north_west, north, north_east, east, south_east, south, south_west, west, rotate, pivot, move
};
inline constexpr std::size_t kTransformBoxPartCount = 11;

[[nodiscard]] constexpr bool transform_box_resizes(TransformBoxPart part) noexcept {
  return part <= TransformBoxPart::west;
}

// The owner-local map from incoming to transformed artwork.
[[nodiscard]] core::AffineTransform transform_box_matrix(const TransformBox&) noexcept;
// The transformed bounds' corners, owner-local: north west, north east, south east, south west.
[[nodiscard]] std::array<core::Point, 4> transform_box_quad(const TransformBox&) noexcept;
// Where the pivot lands on the transformed artwork, owner-local: the rotation centre.
[[nodiscard]] core::Point transform_box_pivot(const TransformBox&) noexcept;

// The values a drag of `part` gives, from owner-local `start_pointer` to `pointer`.
// Resizing keeps the opposite side or corner in place; `proportional` (Shift) keeps the
// aspect. A Pivot drag moves the pivot under the pointer and keeps the artwork in place.
// `rotation_delta` is the rotate handle's continuous, snapped turn in degrees.
[[nodiscard]] TransformBoxValues transform_box_drag(const TransformBox& start, TransformBoxPart part,
    core::Point start_pointer, core::Point pointer, double rotation_delta, bool proportional) noexcept;

// The values Reset of `part` gives: Scale 1, Rotation 0, Position 0, or Pivot 0 with the
// artwork kept in place.
[[nodiscard]] TransformBoxValues transform_box_reset(const TransformBox& start, TransformBoxPart part) noexcept;

}  // namespace vecto::ui::windows
