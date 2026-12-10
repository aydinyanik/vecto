#include "coverage_lattice.hpp"

#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {
void unite_coverage_bounds(Rect& bounds, bool& any, Rect add) noexcept {
  if (!(add.width >= 0 && add.height >= 0) || !std::isfinite(add.x) || !std::isfinite(add.y)) return;
  if (!any) { bounds = add; any = true; return; }
  const double right = std::max(bounds.x + bounds.width, add.x + add.width);
  const double bottom = std::max(bounds.y + bounds.height, add.y + add.height);
  bounds.x = std::min(bounds.x, add.x);
  bounds.y = std::min(bounds.y, add.y);
  bounds.width = right - bounds.x;
  bounds.height = bottom - bounds.y;
}

namespace {
Point lerp(Point a, Point b, double t) noexcept { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }
}  // namespace

// Contours as coverage_polylines, each curve split finely enough for the lattice.
std::vector<std::vector<Point>> coverage_polylines(const CanonicalPath& path, double cell) {
  std::vector<std::vector<Point>> result;
  Point current{}, start{};
  const auto pieces = [&](std::span<const Point> hull) {
    double length = 0;
    for (std::size_t i = 1; i < hull.size(); ++i) length += std::hypot(hull[i].x - hull[i - 1].x, hull[i].y - hull[i - 1].y);
    return std::clamp(int(std::ceil(length / std::max(cell * 0.5, 1e-12))), 1, 64);
  };
  for (const auto& e : path.elements) {
    switch (e.verb) {
      case PathVerb::move:
        result.push_back({e.points[0]});
        current = start = e.points[0];
        break;
      case PathVerb::line:
        if (result.empty()) result.push_back({current});
        result.back().push_back(e.points[0]);
        current = e.points[0];
        break;
      case PathVerb::quadratic: {
        if (result.empty()) result.push_back({current});
        const std::array hull{current, e.points[0], e.points[1]};
        const int n = pieces(hull);
        for (int k = 1; k <= n; ++k) {
          const double t = double(k) / n;
          result.back().push_back(lerp(lerp(hull[0], hull[1], t), lerp(hull[1], hull[2], t), t));
        }
        current = e.points[1];
        break;
      }
      case PathVerb::cubic: {
        if (result.empty()) result.push_back({current});
        const std::array hull{current, e.points[0], e.points[1], e.points[2]};
        const int n = pieces(hull);
        for (int k = 1; k <= n; ++k) {
          const double t = double(k) / n;
          const Point a = lerp(hull[0], hull[1], t), b = lerp(hull[1], hull[2], t), c = lerp(hull[2], hull[3], t);
          result.back().push_back(lerp(lerp(a, b, t), lerp(b, c, t), t));
        }
        current = e.points[2];
        break;
      }
      case PathVerb::close:
        if (!result.empty() && !(current == start)) result.back().push_back(start);
        current = start;
        break;
    }
  }
  return result;
}

double coverage_segment_distance(Point p, Point a, Point b) noexcept {
  const Point d{b.x - a.x, b.y - a.y};
  const double length = d.x * d.x + d.y * d.y;
  const double t = length > 0 ? std::clamp(((p.x - a.x) * d.x + (p.y - a.y) * d.y) / length, 0.0, 1.0) : 0.0;
  return std::hypot(p.x - (a.x + d.x * t), p.y - (a.y + d.y * t));
}

// Nodes within `radius` of a polyline.
void cover_polyline(const CoverageLattice& lattice, std::vector<std::uint8_t>& covered, std::span<const Point> line,
                    double radius) {
  for (std::size_t s = 0; s < line.size(); ++s) {
    const Point a = line[s], b = line[s + 1 < line.size() ? s + 1 : s];
    const auto first = [&](double v, std::int64_t origin) { return std::int64_t(std::floor((v - radius) / lattice.cell)) - origin; };
    const auto last = [&](double v, std::int64_t origin) { return std::int64_t(std::ceil((v + radius) / lattice.cell)) - origin; };
    const auto i_low = std::max<std::int64_t>(0, first(std::min(a.x, b.x), lattice.i0));
    const auto i_high = std::min<std::int64_t>(lattice.columns - 1, last(std::max(a.x, b.x), lattice.i0));
    const auto j_low = std::max<std::int64_t>(0, first(std::min(a.y, b.y), lattice.j0));
    const auto j_high = std::min<std::int64_t>(lattice.rows - 1, last(std::max(a.y, b.y), lattice.j0));
    for (auto j = j_low; j <= j_high; ++j)
      for (auto i = i_low; i <= i_high; ++i)
        if (coverage_segment_distance(lattice.at(std::int32_t(i), std::int32_t(j)), a, b) <= radius)
          covered[lattice.index(std::int32_t(i), std::int32_t(j))] = 1;
  }
}

// Scanline fill at node rows with the path's fill rule.
void cover_fill(const CoverageLattice& lattice, std::vector<std::uint8_t>& covered, const CanonicalPath& path) {
  const auto lines = coverage_polylines(path, lattice.cell);
  struct Crossing { double x; int direction; };
  std::vector<Crossing> crossings;
  for (std::int32_t j = 0; j < lattice.rows; ++j) {
    const double y = double(lattice.j0 + j) * lattice.cell;
    crossings.clear();
    for (const auto& line : lines) {
      if (line.size() < 2) continue;
      for (std::size_t s = 0; s < line.size(); ++s) {
        // Every contour closes for filling.
        const Point a = line[s], b = line[(s + 1) % line.size()];
        if ((a.y <= y) == (b.y <= y)) continue;
        crossings.push_back({a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x), b.y > a.y ? 1 : -1});
      }
    }
    std::ranges::sort(crossings, {}, &Crossing::x);
    int winding = 0;
    for (std::size_t c = 0; c + 1 < crossings.size(); ++c) {
      winding += crossings[c].direction;
      const bool inside = path.fill_rule == FillRule::even_odd ? (c % 2 == 0) : winding != 0;
      if (!inside) continue;
      const auto i_low = std::max<std::int64_t>(0, std::int64_t(std::ceil(crossings[c].x / lattice.cell)) - lattice.i0);
      const auto i_high = std::min<std::int64_t>(lattice.columns - 1,
                                                 std::int64_t(std::floor(crossings[c + 1].x / lattice.cell)) - lattice.i0);
      for (auto i = i_low; i <= i_high; ++i) covered[lattice.index(std::int32_t(i), j)] = 1;
    }
  }
  // Thin shapes still reach the lattice through their outline.
  for (const auto& line : lines) cover_polyline(lattice, covered, line, lattice.cell * 0.75);
}

void cover_raster(const CoverageLattice& lattice, std::vector<std::uint8_t>& covered, const CoverageRaster& raster) {
  if (raster.width == 0 || raster.height == 0 || raster.alpha.size() != std::size_t(raster.width) * raster.height) return;
  const auto back = inverse(raster.space_to_pixel);
  if (!back) return;
  Rect bounds{};
  bool any = false;
  for (const Point corner : {Point{0, 0}, Point{double(raster.width), 0}, Point{0, double(raster.height)},
                             Point{double(raster.width), double(raster.height)}}) {
    const Point p = transform_point(*back, corner);
    unite_coverage_bounds(bounds, any, {p.x, p.y, 0, 0});
  }
  const auto i_low = std::max<std::int64_t>(0, std::int64_t(std::floor(bounds.x / lattice.cell)) - lattice.i0);
  const auto i_high = std::min<std::int64_t>(lattice.columns - 1,
                                             std::int64_t(std::ceil((bounds.x + bounds.width) / lattice.cell)) - lattice.i0);
  const auto j_low = std::max<std::int64_t>(0, std::int64_t(std::floor(bounds.y / lattice.cell)) - lattice.j0);
  const auto j_high = std::min<std::int64_t>(lattice.rows - 1,
                                             std::int64_t(std::ceil((bounds.y + bounds.height) / lattice.cell)) - lattice.j0);
  const double quarter = lattice.cell * 0.25;
  for (auto j = j_low; j <= j_high; ++j)
    for (auto i = i_low; i <= i_high; ++i) {
      auto& slot = covered[lattice.index(std::int32_t(i), std::int32_t(j))];
      if (slot) continue;
      const Point center = lattice.at(std::int32_t(i), std::int32_t(j));
      // Several taps per cell keep lines thinner than a cell.
      for (const Point offset : {Point{0, 0}, Point{-quarter, -quarter}, Point{quarter, -quarter},
                                 Point{-quarter, quarter}, Point{quarter, quarter}}) {
        const Point p = transform_point(raster.space_to_pixel, {center.x + offset.x, center.y + offset.y});
        const auto x = std::int64_t(std::floor(p.x)), y = std::int64_t(std::floor(p.y));
        if (x < 0 || y < 0 || x >= raster.width || y >= raster.height) continue;
        if (raster.alpha[std::size_t(y) * raster.width + std::size_t(x)] >= 26) { slot = 1; break; }
      }
    }
}

std::optional<Rect> coverage_source_bounds(const CoverageSource& source) noexcept {
  Rect bounds{};
  bool any = false;
  for (const auto& fill : source.fills)
    if (fill && !fill->elements.empty()) unite_coverage_bounds(bounds, any, fill->bounds);
  for (const auto& [line, half] : source.strokes)
    if (line && !line->elements.empty())
      unite_coverage_bounds(bounds, any, {line->bounds.x - half, line->bounds.y - half, line->bounds.width + 2 * half,
                                          line->bounds.height + 2 * half});
  for (const auto& raster : source.rasters)
    if (const auto back = inverse(raster.space_to_pixel))
      for (const Point corner : {Point{0, 0}, Point{double(raster.width), 0}, Point{0, double(raster.height)},
                                 Point{double(raster.width), double(raster.height)}}) {
        const Point p = transform_point(*back, corner);
        unite_coverage_bounds(bounds, any, {p.x, p.y, 0, 0});
      }
  if (!any) return std::nullopt;
  return bounds;
}

void cover_source(const CoverageLattice& lattice, std::vector<std::uint8_t>& covered, const CoverageSource& source) {
  for (const auto& fill : source.fills)
    if (fill) cover_fill(lattice, covered, *fill);
  for (const auto& [line, half] : source.strokes)
    if (line)
      for (const auto& polyline : coverage_polylines(*line, lattice.cell))
        cover_polyline(lattice, covered, polyline, std::max(half, lattice.cell * 0.75));
  for (const auto& raster : source.rasters) cover_raster(lattice, covered, raster);
}
}  // namespace vecto::core
