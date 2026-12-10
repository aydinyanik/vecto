#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

// Unit marker shapes drawn at points (geometry/marker_shapes.hpp builds them).
enum class MarkerShape : std::uint8_t { circle, square, triangle, diamond, pentagon, hexagon };

inline constexpr std::array<std::string_view, 6> kMarkerShapeNames{
    "circle", "square", "triangle", "diamond", "pentagon", "hexagon"};

[[nodiscard]] constexpr std::string_view marker_shape_name(MarkerShape value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kMarkerShapeNames.size() ? kMarkerShapeNames[index] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<MarkerShape> parse_marker_shape(std::string_view value) noexcept {
  for (std::size_t index = 0; index < kMarkerShapeNames.size(); ++index)
    if (kMarkerShapeNames[index] == value) return static_cast<MarkerShape>(index);
  return std::nullopt;
}

// Bezier Handles draws the Bezier structure of its child paths: anchor markers,
// handle-end markers and the tangent lines between them (docs/features/generators.md).
// Sizes and lengths are generator-local units; the source curves never change.
struct BezierHandlesIntent final {
  MarkerShape anchor_shape{MarkerShape::circle};
  double anchor_size{10.0};  // bounding extent of each anchor marker
  MarkerShape handle_shape{MarkerShape::circle};
  double handle_size{8.0};
  double tangent_length{100.0};  // percent of the drawn anchor-to-handle vector
  double rotation{};  // degrees, both marker kinds, added to the path direction when aligned
  bool align_to_path{true};  // markers point along the path (anchors) or the handle (handle ends)
  bool flip_direction{};  // aligned markers point the other way (handle triangles inward)
  bool show_source{true};  // the child paths keep drawing beneath the visualization
  friend bool operator==(const BezierHandlesIntent&, const BezierHandlesIntent&) = default;
};

inline constexpr double kBezierHandlesMaximumSize = 1'000'000.0;
inline constexpr double kBezierHandlesMaximumLength = 10'000.0;

}  // namespace vecto::core
