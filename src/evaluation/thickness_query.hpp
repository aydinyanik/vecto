#pragma once
// CPU queries of a thickness Medial: single points (Field samples) and pixel
// grids (the no-GPU fallback of the Thickness Fill). Exact; never sampled.
#include "thickness_medial.hpp"
#include <cstddef>
#include <vector>

namespace vecto::core::thickness {

// Nonzero winding of the medial's contours at p.
[[nodiscard]] bool inside(const Medial& medial, Point p) noexcept;
// Local thickness (twice the largest inscribed radius whose disk contains p),
// capped at 2 * radius_limit; 0 outside.
[[nodiscard]] double thickness_at(const Medial& medial, Point p) noexcept;

// Pixel centre (i, j) is origin + (i + 0.5) * x_step + (j + 0.5) * y_step.
struct Grid final {
  Point origin, x_step, y_step;
  std::size_t width{}, height{};
  // Pixels outside the shape that touch an inside pixel take the largest such
  // neighbour, so anti-aliased fill edges read the thickness beside them.
  bool extend_edges{};
};
// Thickness per pixel, row-major; 16x16 tiles run on the shared work pool.
[[nodiscard]] std::vector<float> thickness_grid(const Medial& medial, const Grid& grid);

}  // namespace vecto::core::thickness
