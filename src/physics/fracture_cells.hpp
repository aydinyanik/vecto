#pragma once

#include "vecto/core/document_primitives.hpp"
#include "vecto/core/physics_fracture.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace vecto::core::fracture {

// Convex polygons with positive signed area in a y-down frame (clockwise on screen),
// matching the collision proxy pieces. All coordinates are the breaking body's initial
// artboard-axis frame in document units.
using Polygon = std::vector<Point>;

struct CellRequest final {
  Rect bounds;                    // region the cells tile; covers every collider and visual
  Point impact;
  std::size_t count{};            // requested debris cells, 2..128
  double radius{};                // debris zone around the impact; beyond it the body stays whole
  double focus{};                 // 0..1, pulls seeds toward the impact
  FracturePattern pattern{FracturePattern::voronoi};
  double grain_angle{};           // radians, Splinter grain direction
  double min_size{};              // smallest seed spacing
  std::uint64_t seed{};
  std::function<bool(Point)> inside; // seed preference test; null accepts every point
};

// Cells tiling the request bounds. Debris cells lie in the impact zone; the others are
// chunks, larger with distance, split into one fragment per connected material part.
struct CellLayout final {
  std::vector<Polygon> cells;
  std::vector<char> debris;
};

struct Fragment final {
  std::vector<Polygon> cells;     // tiling cells merged into this fragment (visual clip regions)
  std::vector<Polygon> pieces;    // collider pieces: parent pieces clipped by the cells
  double area{};
  Point centroid{};
  bool remainder{};               // a chunk beyond the impact zone; stays breakable like the body
};

[[nodiscard]] double signed_area(const Polygon&) noexcept;
// Sutherland-Hodgman against a convex clip; both inputs convex with positive area.
[[nodiscard]] Polygon clip_convex(const Polygon& subject, const Polygon& clip);
// Splits a convex polygon into fan pieces of at most `limit` vertices.
[[nodiscard]] std::vector<Polygon> split_convex(const Polygon&, std::size_t limit);
[[nodiscard]] bool contains_convex(const Polygon&, Point) noexcept;

// Seeds and tiles the request's bounds with convex cells. Deterministic for a request.
[[nodiscard]] CellLayout make_cells(const CellRequest&);

// Clips `parent` pieces by every cell. Each debris cell is a fragment; each chunk cell
// gives one fragment per connected part. Fragments whose collider
// area is below `min_area` (or that have no usable piece) merge into a usable neighbor.
// `usable` decides whether a clipped piece can become a solver shape. Fewer than two
// usable fragments mean the body cannot break and the result is empty.
[[nodiscard]] std::vector<Fragment> make_fragments(const CellLayout& layout,
    const std::vector<Polygon>& parent, double min_area,
    const std::function<bool(const Polygon&)>& usable);

}  // namespace vecto::core::fracture
