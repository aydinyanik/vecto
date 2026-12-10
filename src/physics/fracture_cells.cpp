#include "fracture_cells.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core::fracture {
namespace {

std::uint64_t mix(std::uint64_t& state) noexcept {
  std::uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
  return z ^ (z >> 31);
}
double uniform(std::uint64_t& state) noexcept { return double(mix(state) >> 11) * 0x1.0p-53; }

double cross(Point a, Point b, Point c) noexcept { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

// Keeps the part of `polygon` where n·p <= d.
Polygon clip_half_plane(const Polygon& polygon, Point n, double d) {
  Polygon result;
  if (polygon.empty()) return result;
  result.reserve(polygon.size() + 1);
  for (std::size_t i = 0; i < polygon.size(); ++i) {
    const auto a = polygon[i], b = polygon[(i + 1) % polygon.size()];
    const double da = n.x * a.x + n.y * a.y - d, db = n.x * b.x + n.y * b.y - d;
    if (da <= 0) result.push_back(a);
    if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
      const double t = da / (da - db);
      result.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
    }
  }
  return result.size() >= 3 ? result : Polygon{};
}

// Seeds the metric space through `metric` (an orientation-preserving linear map).
struct Metric final {
  double a{1}, b{}, c{}, d{1};  // p' = (a x + c y, b x + d y)
  [[nodiscard]] Point apply(Point p) const noexcept { return {a * p.x + c * p.y, b * p.x + d * p.y}; }
  [[nodiscard]] Point invert(Point p) const noexcept {
    const double det = a * d - b * c;
    return {(d * p.x - c * p.y) / det, (-b * p.x + a * p.y) / det};
  }
};

// Splinter compresses the grain direction so cells grow this much longer along it.
constexpr double kSplinterStretch = 5.0;
Metric metric_of(const CellRequest& request) noexcept {
  if (request.pattern != FracturePattern::splinter) return {};
  constexpr double stretch = kSplinterStretch;
  const double c = std::cos(request.grain_angle), s = std::sin(request.grain_angle);
  // Rotate the grain onto +x, then scale x.
  return {c / stretch, -s, s / stretch, c};
}

// Debris seeds fill a disk around the impact in metric space (an ellipse along the
// grain for Splinter, with the area of the authored radius). Beyond it, rings twice as
// far apart with fewer seeds crack the rest into larger chunks the farther they are.
// A zone covering the whole body has no rings.
struct Seeds final {
  std::vector<Point> points;
  std::size_t debris{};
};
Seeds seeds_of(const CellRequest& request, const Metric& metric, double stretch) {
  std::uint64_t state = request.seed ^ 0x5bd1e9955bd1e995ULL;
  const auto& box = request.bounds;
  const double spacing = std::max(request.min_size * 0.6, 1e-6);
  const double zone = request.radius / std::sqrt(stretch);
  const auto center = metric.apply(request.impact);
  double reach{};
  for (const auto corner : {Point{box.x, box.y}, Point{box.x + box.width, box.y},
                            Point{box.x, box.y + box.height}, Point{box.x + box.width, box.y + box.height}}) {
    const auto m = metric.apply(corner);
    reach = std::max(reach, std::hypot(m.x - center.x, m.y - center.y));
  }
  const bool whole = zone * 1.3 >= reach;
  const double extent = whole ? reach : zone;
  Seeds result;
  std::vector<Point> metric_seeds;
  const auto try_accept = [&](Point m) {
    const auto p = metric.invert(m);
    if (p.x < box.x || p.y < box.y || p.x > box.x + box.width || p.y > box.y + box.height) return false;
    if (std::ranges::any_of(metric_seeds, [&](Point other) { return std::hypot(other.x - m.x, other.y - m.y) < spacing; }))
      return false;
    result.points.push_back(p); metric_seeds.push_back(m);
    return true;
  };
  if (request.pattern == FracturePattern::radial) {
    // Glass: rings of wedge seeds around the impact, denser and smaller near it.
    const auto rings = std::max<std::size_t>(2, std::size_t(std::lround(std::sqrt(double(request.count) / 2.5))));
    const double total_weight = double(rings * (rings + 1)) / 2.0;
    for (std::size_t ring = 0; ring < rings && result.points.size() < request.count; ++ring) {
      const auto spokes = std::max<std::size_t>(3, std::size_t(std::lround(double(request.count) * double(ring + 1) / total_weight)));
      const double radius = extent * std::pow((double(ring) + 0.55) / double(rings), 1.0 + request.focus * 1.5);
      const double offset = uniform(state);
      for (std::size_t spoke = 0; spoke < spokes && result.points.size() < request.count; ++spoke) {
        const double angle = 2 * std::numbers::pi * (double(spoke) + offset + (uniform(state) - 0.5) * 0.35) / double(spokes);
        const double r = radius * (0.85 + 0.3 * uniform(state));
        (void)try_accept({center.x + std::cos(angle) * r, center.y + std::sin(angle) * r});
      }
    }
  } else {
    const double power = 0.5 + request.focus;
    for (std::size_t i = 0; i < request.count; ++i)
      for (int attempt = 0; attempt < 24; ++attempt) {
        const double r = extent * std::pow(std::max(uniform(state), 1e-9), power);
        const double angle = 2 * std::numbers::pi * uniform(state);
        const Point m{center.x + std::cos(angle) * r, center.y + std::sin(angle) * r};
        if (request.inside && !request.inside(metric.invert(m))) continue;
        if (try_accept(m)) break;
      }
  }
  result.debris = result.points.size();
  if (whole) return result;
  int count = 5;
  for (double radius = zone * 1.8; radius < reach * 1.2; radius *= 2, count = std::max(2, count - 1)) {
    const double offset = uniform(state);
    for (int i = 0; i < count; ++i) {
      const double angle = 2 * std::numbers::pi * (double(i) + offset + (uniform(state) - 0.5) * 0.5) / count;
      const double r = radius * (0.85 + 0.3 * uniform(state));
      result.points.push_back(metric.invert({center.x + std::cos(angle) * r, center.y + std::sin(angle) * r}));
    }
  }
  return result;
}

Point centroid_of(const Polygon& polygon, double& area) noexcept {
  double a{}, cx{}, cy{};
  for (std::size_t i = 0; i < polygon.size(); ++i) {
    const auto p = polygon[i], q = polygon[(i + 1) % polygon.size()];
    const double w = p.x * q.y - q.x * p.y;
    a += w; cx += (p.x + q.x) * w; cy += (p.y + q.y) * w;
  }
  area = a * 0.5;
  if (std::abs(a) < 1e-12) return polygon.empty() ? Point{} : polygon.front();
  return {cx / (3 * a), cy / (3 * a)};
}

Rect bounds_of(const Polygon& polygon) noexcept {
  double left = polygon.front().x, top = polygon.front().y, right = left, bottom = top;
  for (const auto p : polygon) {
    left = std::min(left, p.x); top = std::min(top, p.y);
    right = std::max(right, p.x); bottom = std::max(bottom, p.y);
  }
  return {left, top, right - left, bottom - top};
}

std::size_t shared_vertices(const Polygon& a, const Polygon& b, double tolerance) noexcept {
  std::size_t count{};
  for (const auto p : a)
    for (const auto q : b)
      if (std::abs(p.x - q.x) <= tolerance && std::abs(p.y - q.y) <= tolerance) { ++count; break; }
  return count;
}

}  // namespace

double signed_area(const Polygon& polygon) noexcept {
  double area{};
  for (std::size_t i = 0; i < polygon.size(); ++i) {
    const auto p = polygon[i], q = polygon[(i + 1) % polygon.size()];
    area += p.x * q.y - q.x * p.y;
  }
  return area * 0.5;
}

bool contains_convex(const Polygon& polygon, Point p) noexcept {
  if (polygon.size() < 3) return false;
  for (std::size_t i = 0; i < polygon.size(); ++i)
    if (cross(polygon[i], polygon[(i + 1) % polygon.size()], p) < 0) return false;
  return true;
}

Polygon clip_convex(const Polygon& subject, const Polygon& clip) {
  Polygon result = subject;
  for (std::size_t i = 0; i < clip.size() && !result.empty(); ++i) {
    const auto a = clip[i], b = clip[(i + 1) % clip.size()];
    // Inside is cross(a, b, p) >= 0, that is n·p <= n·a with n the edge's outward normal.
    const Point n{b.y - a.y, a.x - b.x};
    result = clip_half_plane(result, n, n.x * a.x + n.y * a.y);
  }
  return result;
}

std::vector<Polygon> split_convex(const Polygon& polygon, std::size_t limit) {
  if (polygon.size() <= limit) return {polygon};
  std::vector<Polygon> result;
  for (std::size_t first = 1; first + 1 < polygon.size(); first += limit - 2) {
    Polygon piece{polygon.front()};
    for (std::size_t i = first; i < polygon.size() && piece.size() < limit; ++i) piece.push_back(polygon[i]);
    if (piece.size() >= 3) result.push_back(std::move(piece));
  }
  return result;
}

CellLayout make_cells(const CellRequest& request) {
  if (!(request.bounds.width > 0) || !(request.bounds.height > 0) || request.count < 2) return {};
  const auto metric = metric_of(request);
  const auto seeds = seeds_of(request, metric, request.pattern == FracturePattern::splinter ? kSplinterStretch : 1.0);
  if (seeds.debris == 0 || seeds.points.size() < 2) return {};
  std::vector<Point> mapped(seeds.points.size());
  std::ranges::transform(seeds.points, mapped.begin(), [&](Point p) { return metric.apply(p); });
  const auto& box = request.bounds;
  Polygon frame{metric.apply({box.x, box.y}), metric.apply({box.x + box.width, box.y}),
                metric.apply({box.x + box.width, box.y + box.height}), metric.apply({box.x, box.y + box.height})};
  if (signed_area(frame) < 0) std::ranges::reverse(frame);
  CellLayout layout;
  layout.cells.reserve(mapped.size());
  for (std::size_t i = 0; i < mapped.size(); ++i) {
    auto cell = frame;
    const auto s = mapped[i];
    for (std::size_t j = 0; j < mapped.size() && !cell.empty(); ++j) {
      if (j == i) continue;
      const auto t = mapped[j];
      const Point n{t.x - s.x, t.y - s.y};
      cell = clip_half_plane(cell, n, 0.5 * ((t.x * t.x + t.y * t.y) - (s.x * s.x + s.y * s.y)));
    }
    if (cell.empty()) continue;
    for (auto& p : cell) p = metric.invert(p);
    if (signed_area(cell) < 0) std::ranges::reverse(cell);
    layout.cells.push_back(std::move(cell));
    layout.debris.push_back(i < seeds.debris);
  }
  return layout;
}

std::vector<Fragment> make_fragments(const CellLayout& layout, const std::vector<Polygon>& parent,
    double min_area, const std::function<bool(const Polygon&)>& usable) {
  const auto& cells = layout.cells;
  struct Part final {
    Polygon polygon;
    double area{};
    Point centroid{};
    Rect bounds{};
    std::size_t cell{};
  };
  std::vector<Part> parts;
  std::vector<Rect> cell_bounds(cells.size()), parent_bounds(parent.size());
  for (std::size_t i = 0; i < parent.size(); ++i) parent_bounds[i] = bounds_of(parent[i]);
  double scale{};
  for (std::size_t i = 0; i < cells.size(); ++i) {
    cell_bounds[i] = bounds_of(cells[i]);
    scale = std::max({scale, cell_bounds[i].width, cell_bounds[i].height});
  }
  const auto overlaps = [](const Rect& a, const Rect& b, double pad) {
    return a.x <= b.x + b.width + pad && b.x <= a.x + a.width + pad && a.y <= b.y + b.height + pad && b.y <= a.y + a.height + pad;
  };
  for (std::size_t i = 0; i < cells.size(); ++i)
    for (std::size_t p = 0; p < parent.size(); ++p) {
      if (!overlaps(cell_bounds[i], parent_bounds[p], 0)) continue;
      const auto clipped = clip_convex(parent[p], cells[i]);
      if (clipped.size() < 3) continue;
      for (auto& polygon : split_convex(clipped, 8)) {
        double area{};
        const auto center = centroid_of(polygon, area);
        if (!(area > 0) || !usable(polygon)) continue;
        const auto bounds = bounds_of(polygon);
        parts.push_back({std::move(polygon), area, center, bounds, i});
      }
    }
  const double tolerance = std::max(scale, 1.0) * 1e-7;
  // A chunk cell's pieces that share an edge are one part; separate material in the same
  // cell (a concave or compound body) becomes separate chunks.
  std::vector<std::size_t> root(parts.size());
  for (std::size_t i = 0; i < root.size(); ++i) root[i] = i;
  const auto find = [&](std::size_t i) { while (root[i] != i) i = root[i] = root[root[i]]; return i; };
  for (std::size_t a = 0; a < parts.size(); ++a) {
    if (layout.debris[parts[a].cell]) continue;
    for (std::size_t b = a + 1; b < parts.size(); ++b)
      if (parts[b].cell == parts[a].cell && overlaps(parts[a].bounds, parts[b].bounds, tolerance) &&
          shared_vertices(parts[a].polygon, parts[b].polygon, tolerance) >= 2)
        root[find(a)] = find(b);
  }
  // Units: one per debris cell and one per connected part of each chunk cell.
  std::vector<std::ptrdiff_t> unit_of_key(cells.size() + parts.size(), -1);
  std::vector<Fragment> units;
  std::vector<std::size_t> part_unit(parts.size());
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const auto key = layout.debris[parts[i].cell] ? parts[i].cell : cells.size() + find(i);
    if (unit_of_key[key] < 0) {
      unit_of_key[key] = std::ptrdiff_t(units.size());
      units.emplace_back().remainder = !layout.debris[parts[i].cell];
    }
    part_unit[i] = std::size_t(unit_of_key[key]);
    auto& unit = units[part_unit[i]];
    unit.centroid = {unit.centroid.x + parts[i].centroid.x * parts[i].area, unit.centroid.y + parts[i].centroid.y * parts[i].area};
    unit.area += parts[i].area;
  }
  for (auto& unit : units) unit.centroid = {unit.centroid.x / unit.area, unit.centroid.y / unit.area};
  std::vector<bool> valid(units.size());
  for (std::size_t u = 0; u < units.size(); ++u) valid[u] = units[u].area >= min_area;
  if (std::ranges::count(valid, true) < 2) return {};
  // Each cell's visual belongs to the unit holding most of its material; empty and
  // undersized cells spread to an adjacent owner, then to the nearest usable unit.
  std::vector<std::ptrdiff_t> owner(cells.size(), -1);
  std::vector<double> best(cells.size(), 0);
  for (std::size_t i = 0; i < parts.size(); ++i)
    if (valid[part_unit[i]] && parts[i].area > best[parts[i].cell]) {
      best[parts[i].cell] = parts[i].area;
      owner[parts[i].cell] = std::ptrdiff_t(part_unit[i]);
    }
  for (bool changed = true; changed;) {
    changed = false;
    for (std::size_t i = 0; i < cells.size(); ++i) {
      if (owner[i] >= 0) continue;
      std::size_t best_shared{};
      std::ptrdiff_t chosen = -1;
      for (std::size_t k = 0; k < cells.size(); ++k) {
        if (owner[k] < 0 || !overlaps(cell_bounds[i], cell_bounds[k], tolerance)) continue;
        const auto shared = shared_vertices(cells[i], cells[k], tolerance);
        if (shared > best_shared) { best_shared = shared; chosen = owner[k]; }
      }
      if (chosen >= 0) { owner[i] = chosen; changed = true; }
    }
  }
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (owner[i] >= 0) continue;
    double area{};
    const auto center = centroid_of(cells[i], area);
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t u = 0; u < units.size(); ++u) {
      if (!valid[u]) continue;
      const double distance = std::hypot(units[u].centroid.x - center.x, units[u].centroid.y - center.y);
      if (distance < nearest) { nearest = distance; owner[i] = std::ptrdiff_t(u); }
    }
  }
  // Undersized units' pieces follow their cell's owner.
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const auto target = valid[part_unit[i]] ? part_unit[i] : std::size_t(owner[parts[i].cell]);
    units[target].pieces.push_back(std::move(parts[i].polygon));
    if (target != part_unit[i]) {
      auto& unit = units[target];
      const double total = unit.area + parts[i].area;
      unit.centroid = {(unit.centroid.x * unit.area + parts[i].centroid.x * parts[i].area) / total,
                       (unit.centroid.y * unit.area + parts[i].centroid.y * parts[i].area) / total};
      unit.area = total;
    }
  }
  for (std::size_t i = 0; i < cells.size(); ++i) units[std::size_t(owner[i])].cells.push_back(cells[i]);
  std::vector<Fragment> result;
  for (std::size_t u = 0; u < units.size(); ++u)
    if (valid[u]) result.push_back(std::move(units[u]));
  return result;
}

}  // namespace vecto::core::fracture
