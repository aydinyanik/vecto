#include "curvature_visibility.hpp"

#include <numbers>
#include <algorithm>
#include <cmath>

namespace vecto::core::curvature {
namespace {
double cross(Point a, Point b) noexcept { return a.x * b.y - a.y * b.x; }
double bounds_distance_squared(Rect r, Point p) noexcept {
  const double x = std::max({r.x - p.x, 0.0, p.x - r.x - r.width});
  const double y = std::max({r.y - p.y, 0.0, p.y - r.y - r.height});
  return x * x + y * y;
}
bool ray_bounds(Rect r, Point p, Point d, double low, double high) noexcept {
  const auto slab = [&](double origin, double direction, double a, double b) {
    if (std::abs(direction) < 1e-15) return origin >= a && origin <= b;
    double t0 = (a - origin) / direction, t1 = (b - origin) / direction;
    if (t0 > t1) std::swap(t0, t1);
    low = std::max(low, t0); high = std::min(high, t1);
    return low <= high;
  };
  return slab(p.x, d.x, r.x, r.x + r.width) && slab(p.y, d.y, r.y, r.y + r.height);
}
}  // namespace

std::shared_ptr<const Visibility> Visibility::build(const std::vector<VisibilitySegment>& source,
                                                   const std::vector<VisibilitySegment>& other,
                                                   ContentFingerprint fingerprint) {
  auto result = std::make_shared<Visibility>();
  result->key = fingerprint;
  for (const auto& edge : source) result->edges.push_back({edge, true});
  for (const auto& edge : other) result->edges.push_back({edge, false});
  auto& edges = result->edges;
  result->nodes.reserve(edges.size() * 2);
  const auto branch = [&](auto&& recurse, std::size_t first, std::size_t last) -> void {
    if (first == last) return;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    bool has_source = false;
    for (auto i = first; i < last; ++i) {
      const auto& e = edges[i].boundary;
      x0 = std::min({x0, e.a.x, e.b.x}); y0 = std::min({y0, e.a.y, e.b.y});
      x1 = std::max({x1, e.a.x, e.b.x}); y1 = std::max({y1, e.a.y, e.b.y});
      has_source = has_source || edges[i].source;
    }
    const auto index = result->nodes.size();
    result->nodes.push_back({{x0, y0, x1 - x0, y1 - y0}, 0, std::uint32_t(first), last - first == 1, has_source});
    if (last - first > 1) {
      const auto middle = first + (last - first) / 2;
      const bool x = x1 - x0 >= y1 - y0;
      std::nth_element(edges.begin() + std::ptrdiff_t(first), edges.begin() + std::ptrdiff_t(middle),
          edges.begin() + std::ptrdiff_t(last), [x](const auto& a, const auto& b) {
            const auto& u = a.boundary; const auto& v = b.boundary;
            return x ? u.a.x + u.b.x < v.a.x + v.b.x : u.a.y + u.b.y < v.a.y + v.b.y;
          });
      recurse(recurse, first, middle); recurse(recurse, middle, last);
    }
    result->nodes[index].escape = std::uint32_t(result->nodes.size());
  };
  branch(branch, 0, edges.size());
  return result;
}

std::optional<VisibilityHit> Visibility::nearest(Point p, double limit) const noexcept {
  double best = limit * limit;
  std::optional<VisibilityHit> result;
  for (std::size_t i = 0; i < nodes.size();) {
    const auto& node = nodes[i];
    if (!node.source || bounds_distance_squared(node.bounds, p) > best) { i = node.escape; continue; }
    ++i;
    if (!node.leaf) continue;
    const auto& edge = edges[node.edge].boundary;
    const double dx = edge.b.x - edge.a.x, dy = edge.b.y - edge.a.y, length2 = dx * dx + dy * dy;
    if (length2 <= 0) continue;
    const double t = std::clamp(((p.x - edge.a.x) * dx + (p.y - edge.a.y) * dy) / length2, 0.0, 1.0);
    const Point delta{p.x - edge.a.x - t * dx, p.y - edge.a.y - t * dy};
    const double distance2 = delta.x * delta.x + delta.y * delta.y;
    if (distance2 > best) continue;
    Point n = t <= 0 ? edge.normal_a : t >= 1 ? edge.normal_b : Point{dy, -dx};
    const double length = std::hypot(n.x, n.y);
    if (length <= 0) continue;
    n.x /= length; n.y /= length;
    best = distance2;
    result = VisibilityHit{std::sqrt(best), n, delta.x * n.x + delta.y * n.y <= 0};
  }
  return result;
}

double Visibility::ray(Point p, Point d, double bias, double distance, bool inverted, bool self, bool other,
                       std::size_t source) const noexcept {
  double closest = distance;
  for (std::size_t i = 0; i < nodes.size();) {
    const auto& node = nodes[i];
    if (!ray_bounds(node.bounds, p, d, bias, closest)) { i = node.escape; continue; }
    ++i;
    if (!node.leaf || node.edge == source) continue;
    const auto& candidate = edges[node.edge];
    if (candidate.source ? !self : !other) continue;
    const auto& e = candidate.boundary;
    const Point segment{e.b.x - e.a.x, e.b.y - e.a.y}, offset{e.a.x - p.x, e.a.y - p.y};
    const double denominator = cross(d, segment);
    if (inverted ? denominator <= 1e-8 : denominator >= -1e-8) continue;
    const double t = cross(offset, segment) / denominator, u = cross(offset, d) / denominator;
    if (t > bias && t < closest && u >= 0 && u <= 1) closest = t;
  }
  return closest;
}

std::size_t Visibility::bytes() const noexcept {
  return sizeof(*this) + nodes.capacity() * sizeof(VisibilityNode) + edges.capacity() * sizeof(VisibilityEdge);
}
Point ray_direction(int index, int count, double spread) noexcept {
  const double sine = (2.0 * (index + 0.5) / count - 1.0) * std::sin(spread * std::numbers::pi / 2);
  return {std::sqrt(std::max(0.0, 1.0 - sine * sine)), sine};
}
}  // namespace vecto::core::curvature
