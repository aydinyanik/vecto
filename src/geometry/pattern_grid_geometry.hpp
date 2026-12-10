#pragma once

#include "vecto/core/document_intents.hpp"
#include "point_math.hpp"
#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace vecto::core::pattern_grid_detail {
using Polygon = std::vector<Point>;
inline constexpr double pi = 3.14159265358979323846;
inline constexpr double root3 = 1.7320508075688772935;
inline constexpr std::size_t cell_budget = 32768;
struct Mesh {
  struct Line {
    Polygon points;
    std::optional<Point> cell_center;
    Line(Polygon p) : points(std::move(p)) {}
    Line(Polygon p, Point c) : points(std::move(p)), cell_center(c) {}
  };
  struct Cell {
    Polygon points;
    std::int64_t pattern{};
    std::uint32_t type{};
    double orientation{};
    std::vector<Line> details;
  };
  std::vector<Cell> cells;
  std::vector<Line> lines;
  void add(Polygon p, std::int64_t pattern = 0, std::uint32_t type = 0,
      std::optional<double> orientation = {}) {
    if (cells.size() >= cell_budget || p.size() < 3) return;
    double longest = 0, angle = 0;
    for (std::size_t i = 0; i < p.size(); ++i) {
      const auto a = p[i], b = p[(i + 1) % p.size()];
      const double x = b.x-a.x, y = b.y-a.y, length = x*x+y*y;
      if (length > longest + 1e-9) { longest = length; angle = std::atan2(y,x); }
    }
    cells.push_back({std::move(p), pattern, type, orientation.value_or(angle), {}});
  }
};
using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::lerp;
using geometry::point_math::midpoint;
inline Point rotate(Point a, double radians) {
  return {a.x*std::cos(radians)-a.y*std::sin(radians), a.x*std::sin(radians)+a.y*std::cos(radians)};
}
inline Point center(const Polygon& p) {
  Point c{}; for (auto a:p) c=add(c,a); return p.empty()?c:mul(c,1.0/p.size());
}
inline Polygon rectangle(double x, double y, double w, double h) {
  return {{x,y},{x+w,y},{x+w,y+h},{x,y+h}};
}
struct Range { int first, last; };
inline Range range(double low, double high, double step, int half_window = 63) {
  const int middle = static_cast<int>(std::floor((low+high)/(2*step)));
  return {std::max(middle-half_window,static_cast<int>(std::floor(low/step))-3),
          std::min(middle+half_window,static_cast<int>(std::ceil(high/step))+3)};
}
Polygon half_plane(const Polygon& polygon, Point normal, double distance);
void periodic(Mesh& mesh, const PatternGridIntent& grid, Rect region);
void radial(Mesh& mesh, const PatternGridIntent& grid, double width, double height);
void voronoi(Mesh& mesh, const PatternGridIntent& grid, double width, double height);
void hat(Mesh& mesh, const PatternGridIntent& grid, Rect region);
void penrose(Mesh& mesh, const PatternGridIntent& grid);
} // namespace vecto::core::pattern_grid_detail
