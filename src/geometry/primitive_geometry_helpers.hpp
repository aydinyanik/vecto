#pragma once

#include "vecto/core/canonical_path.hpp"
#include "vecto/core/primitive_paths.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace vecto::core {

// One corner's fillet, clamped against its two adjacent segments: the arc from
// `incoming` to `outgoing`. Unrounded corners keep both at the vertex.
struct RoundedCorner final {
  Point incoming{};
  Point outgoing{};
  Point control_in{};
  Point control_out{};
  bool rounded{};
};
RoundedCorner round_corner(Point previous, Point vertex, Point next, double radius);

// Radius is evaluated locally against adjacent segments, never written to intent.
CanonicalPath make_rounded_polyline(const std::vector<Point>& vertices,
                                    const std::vector<double>& radii,
                                    bool closed = true);

// The corners of Arrow, Cross, Trapezoid, Parallelogram, Speech Bubble and Tetromino
// (empty when degenerate), and the rounding of corner `index`.
std::vector<Point> primitive_outline_vertices(const PrimitiveIntent& primitive);
double primitive_outline_radius(const PrimitiveIntent& primitive, std::size_t index);
// A Line Grid line's endpoints after its seeded random move, scale and rotation.
std::array<Point, 2> grid_line_controls(const PrimitiveIntent& primitive, std::uint32_t line_index,
                                        Point start, Point end);
// Per point (primitive_point_geometry.cpp); empty for kinds read only as a whole.
std::optional<CanonicalPath> make_point_field_primitive_path(const PrimitiveIntent& primitive,
                                                             const PrimitivePointFields& points);

}  // namespace vecto::core
