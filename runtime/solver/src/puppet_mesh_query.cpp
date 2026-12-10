#include "vecto/core/puppet_mesh_data.hpp"

#include "vecto/core/portable_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <limits>

namespace vecto::core {
namespace {
constexpr double kInfinity = std::numeric_limits<double>::infinity();
// Twice the signed area of triangle abc; positive for counter-clockwise in y-up space.
// The same expression as Vecto's geometry::point_math::orientation.
double orientation(Point a, Point b, Point c) noexcept {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}
}  // namespace

std::optional<std::array<std::int32_t, 2>> PuppetMesh::cell_of(Point p) const noexcept {
  if (columns_ <= 0 || rows_ <= 0) return std::nullopt;
  const double i = std::floor((p.x - bounds.x) / cell_);
  const double j = std::floor((p.y - bounds.y) / cell_);
  if (!(i >= 0 && j >= 0 && i < columns_ && j < rows_)) return std::nullopt;
  return std::array{static_cast<std::int32_t>(i), static_cast<std::int32_t>(j)};
}

void PuppetMesh::index() {
  bounds = {};
  if (rest.empty()) return;
  double left = kInfinity, top = kInfinity, right = -kInfinity, bottom = -kInfinity;
  for (const auto& p : rest) left = std::min(left, p.x), top = std::min(top, p.y), right = std::max(right, p.x), bottom = std::max(bottom, p.y);
  bounds = {left, top, right - left, bottom - top};
  cell_ = std::max({spacing, std::max(bounds.width, bounds.height) / 512, 1e-9});
  columns_ = std::max(1, std::int32_t(std::ceil(bounds.width / cell_)) + 1);
  rows_ = std::max(1, std::int32_t(std::ceil(bounds.height / cell_)) + 1);
  const auto fill = [&](std::size_t count, auto&& box, std::vector<std::uint32_t>& start, std::vector<std::uint32_t>& cells) {
    start.assign(std::size_t(columns_) * std::size_t(rows_) + 1, 0);
    const auto visit = [&](std::size_t item, auto&& use) {
      const Rect b = box(item);
      const auto i0 = std::clamp(std::int32_t(std::floor((b.x - bounds.x) / cell_)), 0, columns_ - 1);
      const auto j0 = std::clamp(std::int32_t(std::floor((b.y - bounds.y) / cell_)), 0, rows_ - 1);
      const auto i1 = std::clamp(std::int32_t(std::floor((b.x + b.width - bounds.x) / cell_)), 0, columns_ - 1);
      const auto j1 = std::clamp(std::int32_t(std::floor((b.y + b.height - bounds.y) / cell_)), 0, rows_ - 1);
      for (auto j = j0; j <= j1; ++j)
        for (auto i = i0; i <= i1; ++i) use(std::size_t(j) * std::size_t(columns_) + std::size_t(i));
    };
    for (std::size_t item = 0; item < count; ++item) visit(item, [&](std::size_t c) { ++start[c + 1]; });
    for (std::size_t c = 1; c < start.size(); ++c) start[c] += start[c - 1];
    cells.resize(start.back());
    std::vector<std::uint32_t> at(start.begin(), start.end() - 1);
    for (std::size_t item = 0; item < count; ++item) visit(item, [&](std::size_t c) { cells[at[c]++] = std::uint32_t(item); });
  };
  const auto box_of = [](std::initializer_list<Point> points) {
    double l = kInfinity, t = kInfinity, r = -kInfinity, b = -kInfinity;
    for (const auto& p : points) l = std::min(l, p.x), t = std::min(t, p.y), r = std::max(r, p.x), b = std::max(b, p.y);
    return Rect{l, t, r - l, b - t};
  };
  fill(triangles.size(), [&](std::size_t t) {
    const auto& v = triangles[t];
    return box_of({rest[v[0]], rest[v[1]], rest[v[2]]});
  }, triangle_start_, triangle_cells_);
  fill(boundary.size(), [&](std::size_t e) { return box_of({rest[boundary[e][0]], rest[boundary[e][1]]}); },
       boundary_start_, boundary_cells_);
}

std::optional<PuppetMeshLocation> PuppetMesh::locate(Point p) const noexcept {
  const auto cell = cell_of(p);
  if (!cell) return std::nullopt;
  const auto c = std::size_t((*cell)[1]) * std::size_t(columns_) + std::size_t((*cell)[0]);
  // A triangle holds p when its smallest barycentric weight is at least -kOnEdge. The
  // weights are relative to the triangle, so the band is independent of the mesh's size.
  // p lies inside a triangle when that weight exceeds kOnEdge; within the band
  // [-kOnEdge, kOnEdge] it lies on an edge or a vertex, which several triangles share.
  // Tie rule: the lowest-index triangle with p inside wins; with none, the lowest-index
  // triangle holding p. The index is compared explicitly, so the pick for a point on a
  // shared edge or vertex does not depend on which weight rounding made largest. In a
  // valid mesh at most one triangle has p more than kOnEdge inside, so points strictly
  // inside a triangle keep that triangle.
  constexpr double kOnEdge = 1e-9;
  std::optional<PuppetMeshLocation> inside;
  std::optional<PuppetMeshLocation> touching;
  for (auto k = triangle_start_[c]; k < triangle_start_[c + 1]; ++k) {
    const auto t = triangle_cells_[k];
    const auto& v = triangles[t];
    const Point a = rest[v[0]], b = rest[v[1]], d = rest[v[2]];
    const double area = orientation(a, b, d);
    if (!(area > 0)) continue;
    const std::array<double, 3> w{orientation(b, d, p) / area, orientation(d, a, p) / area, orientation(a, b, p) / area};
    const double minimum = std::min({w[0], w[1], w[2]});
    if (minimum > kOnEdge) {
      if (!inside || t < inside->triangle) inside = PuppetMeshLocation{t, w};
    } else if (minimum >= -kOnEdge) {
      if (!touching || t < touching->triangle) touching = PuppetMeshLocation{t, w};
    }
  }
  return inside ? inside : touching;
}

std::optional<PuppetBoundaryPoint> PuppetMesh::nearest_boundary(Point p) const noexcept {
  if (boundary.empty() || columns_ <= 0) return std::nullopt;
  const Point clamped{std::clamp(p.x, bounds.x, bounds.x + bounds.width), std::clamp(p.y, bounds.y, bounds.y + bounds.height)};
  const double offset = portable::length(p.x - clamped.x, p.y - clamped.y);
  const auto ci = std::clamp(std::int32_t(std::floor((clamped.x - bounds.x) / cell_)), 0, columns_ - 1);
  const auto cj = std::clamp(std::int32_t(std::floor((clamped.y - bounds.y) / cell_)), 0, rows_ - 1);
  std::optional<PuppetBoundaryPoint> best;
  const auto test = [&](std::uint32_t e) {
    const Point a = rest[boundary[e][0]], b = rest[boundary[e][1]];
    const Point d{b.x - a.x, b.y - a.y};
    const double length = d.x * d.x + d.y * d.y;
    const double t = length > 0 ? std::clamp(((p.x - a.x) * d.x + (p.y - a.y) * d.y) / length, 0.0, 1.0) : 0.0;
    const double distance = portable::length(p.x - (a.x + d.x * t), p.y - (a.y + d.y * t));
    if (!best || distance < best->distance) best = PuppetBoundaryPoint{boundary[e][0], boundary[e][1], t, distance};
  };
  const auto reach = std::max(columns_, rows_);
  for (std::int32_t r = 0; r <= reach; ++r) {
    // Ring r lies at least (r - 1) cells from the clamped point, which is p's projection
    // onto the grid box, so at least hypot(offset, (r - 1) cells) from p.
    if (best && r > 0 && portable::length(offset, (double(r) - 1) * cell_) > best->distance) break;
    for (auto j = cj - r; j <= cj + r; ++j)
      for (auto i = ci - r; i <= ci + r; ++i) {
        if (std::max(std::abs(i - ci), std::abs(j - cj)) != r || i < 0 || j < 0 || i >= columns_ || j >= rows_) continue;
        const auto c = std::size_t(j) * std::size_t(columns_) + std::size_t(i);
        for (auto k = boundary_start_[c]; k < boundary_start_[c + 1]; ++k) test(boundary_cells_[k]);
      }
  }
  return best;
}

void PuppetMesh::boundary_near(Point p, double inner, double outer, void (*call)(void*, const PuppetBoundaryPoint&),
                               void* context) const noexcept {
  if (boundary.empty() || columns_ <= 0 || !(outer >= 0)) return;
  const auto column = [&](double x) { return std::int32_t(std::clamp(std::floor((x - bounds.x) / cell_), -1.0, double(columns_))); };
  const auto row = [&](double y) { return std::int32_t(std::clamp(std::floor((y - bounds.y) / cell_), -1.0, double(rows_))); };
  const auto j0 = std::max(0, row(p.y - outer)), j1 = std::min(rows_ - 1, row(p.y + outer));
  for (auto j = j0; j <= j1; ++j) {
    const double y0 = bounds.y + j * cell_, y1 = y0 + cell_;
    const double near_y = std::max({0.0, y0 - p.y, p.y - y1});
    const double far_y = std::max(std::abs(y0 - p.y), std::abs(y1 - p.y));
    if (near_y > outer) continue;
    const double reach = std::sqrt(outer * outer - near_y * near_y);
    // Cells wholly closer than `inner` hold no edge; the annulus beyond it is scanned.
    const double hollow = inner > far_y ? std::sqrt(inner * inner - far_y * far_y) : -1;
    const auto i0 = std::max(0, column(p.x - reach)), i1 = std::min(columns_ - 1, column(p.x + reach));
    for (auto i = i0; i <= i1; ++i) {
      const double x0 = bounds.x + i * cell_;
      if (x0 > p.x - hollow && x0 + cell_ < p.x + hollow) continue;
      const auto c = std::size_t(j) * std::size_t(columns_) + std::size_t(i);
      for (auto k = boundary_start_[c]; k < boundary_start_[c + 1]; ++k) {
        const auto e = boundary_cells_[k];
        const Point a = rest[boundary[e][0]], b = rest[boundary[e][1]];
        const Point d{b.x - a.x, b.y - a.y};
        const double length = d.x * d.x + d.y * d.y;
        const double t = length > 0 ? std::clamp(((p.x - a.x) * d.x + (p.y - a.y) * d.y) / length, 0.0, 1.0) : 0.0;
        const Point q{a.x + d.x * t, a.y + d.y * t};
        const double distance = portable::length(p.x - q.x, p.y - q.y);
        if (distance > outer) continue;
        // An edge listed in several cells counts in the one holding its nearest point.
        const auto qi = std::clamp(column(q.x), std::clamp(column(std::min(a.x, b.x)), 0, columns_ - 1),
                                   std::clamp(column(std::max(a.x, b.x)), 0, columns_ - 1));
        const auto qj = std::clamp(row(q.y), std::clamp(row(std::min(a.y, b.y)), 0, rows_ - 1),
                                   std::clamp(row(std::max(a.y, b.y)), 0, rows_ - 1));
        if (qi == i && qj == j) call(context, {boundary[e][0], boundary[e][1], t, distance});
      }
    }
  }
}

bool PuppetMesh::touches(Rect r) const noexcept {
  if (columns_ <= 0 || r.x > bounds.x + bounds.width || r.y > bounds.y + bounds.height || r.x + r.width < bounds.x ||
      r.y + r.height < bounds.y)
    return false;
  const auto i0 = std::clamp(std::int32_t(std::floor((r.x - bounds.x) / cell_)), 0, columns_ - 1);
  const auto j0 = std::clamp(std::int32_t(std::floor((r.y - bounds.y) / cell_)), 0, rows_ - 1);
  const auto i1 = std::clamp(std::int32_t(std::floor((r.x + r.width - bounds.x) / cell_)), 0, columns_ - 1);
  const auto j1 = std::clamp(std::int32_t(std::floor((r.y + r.height - bounds.y) / cell_)), 0, rows_ - 1);
  for (auto j = j0; j <= j1; ++j)
    for (auto i = i0; i <= i1; ++i) {
      const auto c = std::size_t(j) * std::size_t(columns_) + std::size_t(i);
      if (triangle_start_[c + 1] > triangle_start_[c]) return true;
    }
  return false;
}

std::size_t PuppetMesh::bytes() const noexcept {
  return rest.size() * sizeof(Point) + triangles.size() * 12 + boundary.size() * 8 + vertex_component.size() * 4 +
         (triangle_start_.size() + triangle_cells_.size() + boundary_start_.size() + boundary_cells_.size()) * 4;
}

}  // namespace vecto::core
