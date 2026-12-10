#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/core/physics.hpp"
#include <stop_token>

namespace vecto::geometry {
// Coordinates include the initial affine remainder, but exclude body translation.
using CollisionPolygon = std::vector<core::Point>;
struct CollisionProxy final {
  std::vector<CollisionPolygon> pieces;
  double area{};
  std::size_t flattened_vertices{};
  std::string diagnostic;
  bool cancelled{};
};
// Each input is an independent filled region; the result is their geometric union.
// Winding is resolved per input before union, so overlapping Group members never
// double their mass or cancel each other's holes. No paint participates.
[[nodiscard]] CollisionProxy build_collision_proxy(
    const std::vector<core::CanonicalPath>& regions, double tolerance,
    double units_per_meter, core::CollisionShapeMode mode,
    std::stop_token stop = {});
} // namespace vecto::geometry
