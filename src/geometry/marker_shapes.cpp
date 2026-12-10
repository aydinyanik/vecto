#include "vecto/geometry/marker_shapes.hpp"

#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::geometry {
namespace {

unsigned polygon_sides(core::MarkerShape shape) {
  switch (shape) {
    case core::MarkerShape::triangle: return 3;
    case core::MarkerShape::diamond: return 4;
    case core::MarkerShape::pentagon: return 5;
    case core::MarkerShape::hexagon: return 6;
    case core::MarkerShape::circle:
    case core::MarkerShape::square: break;
  }
  return 0;
}

}  // namespace

core::CanonicalPath unit_marker_path(core::MarkerShape shape) {
  if (shape == core::MarkerShape::circle) return core::make_rounded_rectangle_path(1, 1, .5);
  if (shape == core::MarkerShape::square) return core::make_rounded_rectangle_path(1, 1, 0);
  const unsigned count = polygon_sides(shape);
  core::CanonicalPath path;
  for (unsigned i = 0; i < count; ++i) {
    const auto angle = -std::numbers::pi / 2 + i * 2 * std::numbers::pi / count;
    const core::Point point{.5 * std::cos(angle), .5 * std::sin(angle)};
    path.elements.push_back({i ? core::PathVerb::line : core::PathVerb::move, {{point}}});
  }
  path.elements.push_back({core::PathVerb::close, {}});
  path.bounds = {-.5, -.5, 1, 1};
  return path;
}

std::shared_ptr<const core::CanonicalPath> shared_unit_marker_path(core::MarkerShape shape) {
  static const auto paths = [] {
    std::array<std::shared_ptr<const core::CanonicalPath>, core::kMarkerShapeNames.size()> result;
    for (std::size_t i = 0; i < result.size(); ++i)
      result[i] = std::make_shared<const core::CanonicalPath>(unit_marker_path(static_cast<core::MarkerShape>(i)));
    return result;
  }();
  return paths[std::min(static_cast<std::size_t>(shape), paths.size() - 1)];
}

double unit_marker_extent(core::MarkerShape shape) {
  const unsigned count = polygon_sides(shape);
  if (count == 0) return 1.0;
  double low_x = 0, high_x = 0, low_y = 0, high_y = 0;
  for (unsigned i = 0; i < count; ++i) {
    const auto angle = -std::numbers::pi / 2 + i * 2 * std::numbers::pi / count;
    low_x = std::min(low_x, .5 * std::cos(angle));
    high_x = std::max(high_x, .5 * std::cos(angle));
    low_y = std::min(low_y, .5 * std::sin(angle));
    high_y = std::max(high_y, .5 * std::sin(angle));
  }
  return std::max(high_x - low_x, high_y - low_y);
}

}  // namespace vecto::geometry
