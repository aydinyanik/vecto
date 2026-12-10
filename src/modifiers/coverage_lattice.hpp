#pragma once
#include "vecto/core/canonical_path.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace vecto::core {

// Artwork alpha on a pixel grid, placed in some shared space.
struct CoverageRaster final {
  AffineTransform space_to_pixel;  // pixel centers at (x + .5, y + .5)
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> alpha;  // row-major
};
// Artwork in one shared space: fills, stroke centerlines with half widths and rasters.
struct CoverageSource final {
  std::vector<std::shared_ptr<const CanonicalPath>> fills;
  std::vector<std::pair<std::shared_ptr<const CanonicalPath>, double>> strokes;  // centerline, half width
  std::vector<CoverageRaster> rasters;
};

// A square node lattice whose nodes sit at multiples of `cell`.
struct CoverageLattice final {
  std::int64_t i0{}, j0{};  // first node, in multiples of `cell`
  std::int32_t columns{}, rows{};
  double cell{1};
  [[nodiscard]] std::size_t size() const noexcept { return std::size_t(columns) * std::size_t(rows); }
  [[nodiscard]] Point at(std::int32_t i, std::int32_t j) const noexcept {
    return {double(i0 + i) * cell, double(j0 + j) * cell};
  }
  [[nodiscard]] std::size_t index(std::int32_t i, std::int32_t j) const noexcept {
    return std::size_t(j) * std::size_t(columns) + std::size_t(i);
  }
};

void unite_coverage_bounds(Rect& bounds, bool& any, Rect add) noexcept;
// The bounds of a source's artwork, if it has any.
[[nodiscard]] std::optional<Rect> coverage_source_bounds(const CoverageSource& source) noexcept;
// Contours as polylines, each curve split finely enough for the lattice.
[[nodiscard]] std::vector<std::vector<Point>> coverage_polylines(const CanonicalPath& path, double cell);
[[nodiscard]] double coverage_segment_distance(Point p, Point a, Point b) noexcept;
// Each sets the nodes the artwork covers to 1.
void cover_polyline(const CoverageLattice& lattice, std::vector<std::uint8_t>& covered, std::span<const Point> line,
                    double radius);
void cover_fill(const CoverageLattice& lattice, std::vector<std::uint8_t>& covered, const CanonicalPath& path);
void cover_raster(const CoverageLattice& lattice, std::vector<std::uint8_t>& covered, const CoverageRaster& raster);
// Fills, strokes (at least three quarters of a cell wide) and rasters together.
void cover_source(const CoverageLattice& lattice, std::vector<std::uint8_t>& covered, const CoverageSource& source);
}  // namespace vecto::core
