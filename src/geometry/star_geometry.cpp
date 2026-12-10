#include "vecto/core/star.hpp"
#include "primitive_geometry_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {

CanonicalPath make_star_path(const PrimitiveIntent& primitive) {
  const auto count = std::min<std::uint32_t>(primitive.point_count, 1024);
  if (count < 2 || primitive.radius <= 0.0 || primitive.inner_radius <= 0.0) return {};
  std::vector<Point> vertices;
  std::vector<double> radii;
  vertices.reserve(static_cast<std::size_t>(count) * 2);
  radii.reserve(static_cast<std::size_t>(count) * 2);
  for (std::uint32_t index = 0; index < count * 2; ++index) {
    const bool outer = index % 2 == 0;
    const double radius = outer ? primitive.radius : primitive.inner_radius;
    const double angle = (-90.0 + 180.0 * index / count) * std::numbers::pi / 180.0;
    vertices.push_back({radius * std::cos(angle), radius * std::sin(angle)});
    radii.push_back(outer ? primitive.corner_radius : primitive.inner_corner_radius);
  }
  return make_rounded_polyline(vertices, radii);
}

} // namespace vecto::core
