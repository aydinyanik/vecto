#include "vecto/core/primitive_paths.hpp"
#include "primitive_point_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {

CanonicalPath make_maurer_rose_path(const PrimitiveIntent& primitive, const PrimitivePointFields* points) {
  CanonicalPath path;
  path.fill_rule = FillRule::even_odd;
  if (!std::isfinite(primitive.radius) || primitive.radius <= 0.0 ||
      !std::isfinite(primitive.start_angle) || primitive.maurer_rose_n < 1 ||
      primitive.maurer_rose_n > 360 || primitive.maurer_rose_d < 1 ||
      primitive.maurer_rose_d > 360) return path;

  constexpr double radians = std::numbers::pi / 180.0;
  // Vertex `index` (1-360) from the origin; radius and rotation may be read per point.
  const auto vertex = [&](const PrimitiveIntent& values, std::size_t index) {
    if (index == 0) return Point{};
    const auto degrees = (index * primitive.maurer_rose_d) % 360;
    const auto phase = (primitive.maurer_rose_n * degrees) % 360;
    const double radius = phase % 180 == 0 ? 0.0 : values.radius * std::sin(phase * radians);
    const double theta = degrees * radians + std::remainder(values.start_angle, 360.0) * radians;
    return Point{radius * std::cos(theta), radius * std::sin(theta)};
  };
  if (points) {
    std::vector<Point> rest;
    for (std::size_t index = 0; index <= 360; ++index) rest.push_back(vertex(primitive, index));
    path = per_point_polyline(primitive, *points, rest, vertex, [](const PrimitiveIntent&, std::size_t) { return 0.0; });
    path.fill_rule = FillRule::even_odd;
    return path;
  }
  const double rotation = std::remainder(primitive.start_angle, 360.0) * radians;
  path.elements.reserve(362);
  path.elements.push_back({PathVerb::move, {}});
  Rect bounds{};
  for (unsigned index = 1; index <= 360; ++index) {
    // Integer degree reduction preserves periodicity and exact visits to the origin.
    const auto degrees = (index * primitive.maurer_rose_d) % 360;
    const auto phase = (primitive.maurer_rose_n * degrees) % 360;
    const double radius = phase % 180 == 0 ? 0.0
        : primitive.radius * std::sin(phase * radians);
    const double theta = degrees * radians + rotation;
    const Point point{radius * std::cos(theta), radius * std::sin(theta)};
    path.elements.push_back({PathVerb::line, {{point, {}, {}}}});
    const double right = std::max(bounds.x + bounds.width, point.x);
    const double bottom = std::max(bounds.y + bounds.height, point.y);
    bounds.x = std::min(bounds.x, point.x);
    bounds.y = std::min(bounds.y, point.y);
    bounds.width = right - bounds.x;
    bounds.height = bottom - bounds.y;
  }
  path.elements.push_back({PathVerb::close, {}});
  path.bounds = bounds;
  return path;
}

} // namespace vecto::core
