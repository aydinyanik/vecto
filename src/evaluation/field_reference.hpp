#pragma once

#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document_primitives.hpp"

#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace vecto::core::field_reference {

// A flattened reference path for Path fields and spline/sampler effectors,
// prepared once and sampled many times.
struct Piece { Point start; Point end; double start_length{}; double length{}; };
struct PieceTangents { Point start; Point end; };
struct Contour {
  std::vector<Piece> pieces;
  // Exact curve tangents at each piece's ends (build_reference with `tangents`), so a
  // flattened curve still reads a smooth direction. Empty otherwise; pieces then read their chord.
  std::vector<PieceTangents> tangents;
  std::vector<Point> polygon;
  double length{};
  bool closed{};
};

struct Nearest {
  double distance_squared{std::numeric_limits<double>::infinity()};
  double length{};  // arc length of the nearest point along all contours
};
// A nearest query's whole answer, for readers of curve data.
struct CurvePoint {
  double distance_squared{std::numeric_limits<double>::infinity()};
  double length{};
  Point point{};
  Point tangent{1.0, 0.0};  // unit, along the path's direction
  bool end{};  // at a piece's end: a corner, a curve end, or the join between flattened pieces
};

class Reference final {
public:
  Reference() = default;
  Reference(std::vector<Contour> contours, FillRule fill_rule);

  [[nodiscard]] const std::vector<Contour>& contours() const noexcept { return contours_; }
  [[nodiscard]] FillRule fill_rule() const noexcept { return fill_rule_; }
  [[nodiscard]] double total_length() const noexcept { return total_length_; }
  // Fill-rule containment, including points exactly on a closed contour.
  [[nodiscard]] bool inside(Point point) const noexcept;
  // Whether any closed contour bounds a fill-rule region, and whether all do.
  [[nodiscard]] bool has_regions() const noexcept { return !closed_.empty(); }
  [[nodiscard]] bool all_regions() const noexcept { return closed_.size() == contours_.size(); }
  // Nearest point on any piece (or only on region boundaries); ties keep the
  // earliest piece in path order. The result is exact whenever its distance is
  // at most `limit`; beyond the limit the search may stop early and return a
  // farther piece or none. Only arc lengths in [low, high] are searched, so a
  // trimmed end reads as the path's real end.
  [[nodiscard]] Nearest nearest(Point point,
      double limit = std::numeric_limits<double>::infinity(), bool regions_only = false,
      double low = -std::numeric_limits<double>::infinity(),
      double high = std::numeric_limits<double>::infinity()) const noexcept;
  // The same search, also resolving the point and its tangent. Ties at a corner keep the
  // earlier piece's end. Nothing found reads an infinite distance.
  [[nodiscard]] CurvePoint closest(Point point,
      double limit = std::numeric_limits<double>::infinity(), bool regions_only = false,
      double low = -std::numeric_limits<double>::infinity(),
      double high = std::numeric_limits<double>::infinity()) const noexcept;

private:
  struct Found { Nearest nearest; std::uint32_t index{std::numeric_limits<std::uint32_t>::max()}; double ratio{}; };
  [[nodiscard]] Found find(Point point, double limit, bool regions_only, double low, double high) const noexcept;
  struct PieceRef { std::uint32_t contour{}, piece{}; double offset{}; };
  struct Edge { Point start; Point end; std::uint32_t polygon{}; };
  void build_grid();
  void build_bands();

  std::vector<Contour> contours_;
  FillRule fill_rule_{FillRule::non_zero};
  double total_length_{};
  // Uniform grid over piece bounds; each cell lists the pieces overlapping it.
  std::vector<PieceRef> pieces_;
  Point grid_origin_{};
  double cell_{1.0};
  int columns_{}, rows_{};
  std::vector<std::uint32_t> cell_start_, cell_pieces_;
  // Horizontal bands of closed-contour edges for ray-cast containment.
  std::vector<std::uint32_t> closed_;  // contour index of each closed polygon
  double band_origin_{}, band_height_{1.0};
  int bands_{};
  std::vector<std::uint32_t> band_start_;
  std::vector<Edge> band_edges_;
};

// Closed contours bound fill-rule regions. `closed` also closes open contours
// (adding their closing piece); `regions` false keeps every contour only a
// curve, so inside() is always false.
[[nodiscard]] Reference build_reference(const CanonicalPath& geometry, AffineTransform relative,
                                        bool regions = true, bool closed = false, double tolerance = 0.2,
                                        bool tangents = false);

struct PathSample { Point point; Point tangent; };
// Point and unit tangent at `distance` along the contour (binary search).
[[nodiscard]] std::optional<PathSample> sample_contour(const Contour& contour, double distance,
                                                       int direction = 1) noexcept;

}  // namespace vecto::core::field_reference
