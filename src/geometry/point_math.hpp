#pragma once

#include "vecto/core/canonical_path.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

// Internal point, cubic and bounds helpers shared by geometry, modifiers and tools.
// Callers import individual names with using-declarations; the nested namespace keeps
// them out of argument-dependent lookup on core::Point. Arithmetic order is part of
// the contract: callers must not reintroduce local copies with a different form.
namespace vecto::geometry::point_math {

using core::Point;

[[nodiscard]] inline Point add(Point a, Point b) noexcept { return {a.x + b.x, a.y + b.y}; }
[[nodiscard]] inline Point sub(Point a, Point b) noexcept { return {a.x - b.x, a.y - b.y}; }
[[nodiscard]] inline Point mul(Point a, double s) noexcept { return {a.x * s, a.y * s}; }
[[nodiscard]] inline double dot(Point a, Point b) noexcept { return a.x * b.x + a.y * b.y; }
[[nodiscard]] inline double cross(Point a, Point b) noexcept { return a.x * b.y - a.y * b.x; }
[[nodiscard]] inline double length(Point a) noexcept { return std::hypot(a.x, a.y); }
// a + (b - a) * t; not the weighted (1 - t) * a + t * b form.
[[nodiscard]] inline Point lerp(Point a, Point b, double t) noexcept { return add(a, mul(sub(b, a), t)); }
// Per-coordinate std::lerp: exactly a at t == 0 and exactly b at t == 1. Only for
// callers whose full-weight result must equal the target bit for bit.
[[nodiscard]] inline Point lerp_exact(Point a, Point b, double t) noexcept {
  return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
}
// (a + b) / 2, rounded once per coordinate.
[[nodiscard]] inline Point midpoint(Point a, Point b) noexcept {
  return {(a.x + b.x) * .5, (a.y + b.y) * .5};
}
[[nodiscard]] inline bool finite_point(Point p) noexcept {
  return std::isfinite(p.x) && std::isfinite(p.y);
}

// Twice the signed area of triangle abc; positive for counter-clockwise in y-up space.
[[nodiscard]] inline double orientation(Point a, Point b, Point c) noexcept {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}
// Positive when p lies inside the circumcircle of counter-clockwise triangle abc.
[[nodiscard]] inline double incircle(Point a, Point b, Point c, Point p) noexcept {
  const double ax = a.x - p.x, ay = a.y - p.y, bx = b.x - p.x, by = b.y - p.y;
  const double cx = c.x - p.x, cy = c.y - p.y;
  return (ax * ax + ay * ay) * (bx * cy - by * cx) - (bx * bx + by * by) * (ax * cy - ay * cx) +
         (cx * cx + cy * cy) * (ax * by - ay * bx);
}

// Bernstein-form cubic position and derivatives.
[[nodiscard]] inline Point cubic_point(Point p0, Point p1, Point p2, Point p3, double t) noexcept {
  const double u = 1.0 - t;
  return add(add(mul(p0, u * u * u), mul(p1, 3.0 * u * u * t)),
             add(mul(p2, 3.0 * u * t * t), mul(p3, t * t * t)));
}
[[nodiscard]] inline Point cubic_derivative(Point p0, Point p1, Point p2, Point p3, double t) noexcept {
  const double u = 1.0 - t;
  return add(add(mul(sub(p1, p0), 3.0 * u * u), mul(sub(p2, p1), 6.0 * u * t)),
             mul(sub(p3, p2), 3.0 * t * t));
}
[[nodiscard]] inline Point cubic_second_derivative(Point p0, Point p1, Point p2, Point p3,
                                                   double t) noexcept {
  return add(mul(add(sub(p2, mul(p1, 2.0)), p0), 6.0 * (1.0 - t)),
             mul(add(sub(p3, mul(p2, 2.0)), p1), 6.0 * t));
}

// Largest singular value of the linear part of a transform.
[[nodiscard]] inline double maximum_scale(const core::AffineTransform& transform) noexcept {
  const double sum = transform.a * transform.a + transform.b * transform.b +
      transform.c * transform.c + transform.d * transform.d;
  const double determinant = transform.a * transform.d - transform.b * transform.c;
  const double discriminant = std::max(0.0, sum * sum - 4.0 * determinant * determinant);
  return std::sqrt(std::max(0.0, 0.5 * (sum + std::sqrt(discriminant))));
}

// Grows bounds to include point; the first call (first == true) seeds them.
inline void include_point(core::Rect& bounds, bool& first, Point point) noexcept {
  if (first) { bounds = {point.x, point.y, 0.0, 0.0}; first = false; return; }
  const double left = std::min(bounds.x, point.x);
  const double top = std::min(bounds.y, point.y);
  const double right = std::max(bounds.x + bounds.width, point.x);
  const double bottom = std::max(bounds.y + bounds.height, point.y);
  bounds = {left, top, right - left, bottom - top};
}

// Tight cubic bounds: handles are not points on the rendered curve.
inline void include_cubic_extrema(core::Rect& bounds, bool& first,
                                  const std::array<Point, 4>& curve) noexcept {
  include_point(bounds, first, curve[0]);
  include_point(bounds, first, curve[3]);
  const auto roots = [](double p0, double p1, double p2, double p3) {
    std::array<double, 2> values{-1.0, -1.0};
    const double a = -p0 + 3.0 * p1 - 3.0 * p2 + p3;
    const double b = 2.0 * (p0 - 2.0 * p1 + p2);
    const double c = p1 - p0;
    if (std::abs(a) <= 1.0e-14) {
      if (std::abs(b) > 1.0e-14) values[0] = -c / b;
    } else {
      const double discriminant = b * b - 4.0 * a * c;
      if (discriminant >= 0.0) {
        const double root = std::sqrt(discriminant);
        values = {(-b - root) / (2.0 * a), (-b + root) / (2.0 * a)};
      }
    }
    return values;
  };
  const auto include = [&](double t) {
    if (t > 0.0 && t < 1.0)
      include_point(bounds, first, cubic_point(curve[0], curve[1], curve[2], curve[3], t));
  };
  for (const auto t : roots(curve[0].x, curve[1].x, curve[2].x, curve[3].x)) include(t);
  for (const auto t : roots(curve[0].y, curve[1].y, curve[2].y, curve[3].y)) include(t);
}

// Number of meaningful entries in PathElement::points for a verb.
[[nodiscard]] inline int control_point_count(core::PathVerb verb) noexcept {
  return verb == core::PathVerb::cubic ? 3 : verb == core::PathVerb::quadratic ? 2 :
      (verb == core::PathVerb::move || verb == core::PathVerb::line ? 1 : 0);
}

// Control-point bounds of a path. A path without points gets empty Rect{} bounds.
inline void update_bounds(core::CanonicalPath& path) noexcept {
  bool first = true;
  double min_x{}, min_y{}, max_x{}, max_y{};
  for (const auto& element : path.elements) {
    const int count = control_point_count(element.verb);
    for (int index = 0; index < count; ++index) {
      const Point p = element.points[static_cast<std::size_t>(index)];
      if (first) { min_x = max_x = p.x; min_y = max_y = p.y; first = false; }
      else { min_x = std::min(min_x, p.x); min_y = std::min(min_y, p.y);
             max_x = std::max(max_x, p.x); max_y = std::max(max_y, p.y); }
    }
  }
  path.bounds = first ? core::Rect{} : core::Rect{min_x, min_y, max_x - min_x, max_y - min_y};
}

struct Midpoint final {
  [[nodiscard]] Point operator()(Point a, Point b) const noexcept { return midpoint(a, b); }
};

// Recursive de Casteljau halving shared by the adaptive flatteners. Each call first
// asks is_flat(cubic) (always evaluated, so stateful predicates see every node), then
// emits flat pieces through emit_piece(cubic) -> bool. At max_depth an unflat piece is emitted
// when emit_at_max_depth is set; otherwise flattening fails. Returns false when emit_piece or
// the depth policy fails, stopping further emission. Mid selects the split arithmetic.
// An emit_piece(cubic, t0, t1) overload also receives the piece's parameter interval
// within [t0, t1] of the original call, halved as (t0 + t1) * 0.5.
template <class IsFlat, class Emit, class Mid = Midpoint>
bool subdivide_cubic(const std::array<Point, 4>& p, int depth, int max_depth,
                     bool emit_at_max_depth, IsFlat& is_flat, Emit& emit_piece, Mid mid = {},
                     double t0 = 0.0, double t1 = 1.0) {
  const auto leaf = [&] {
    if constexpr (std::is_invocable_v<Emit&, const std::array<Point, 4>&, double, double>)
      return emit_piece(p, t0, t1);
    else
      return emit_piece(p);
  };
  if (is_flat(p)) return leaf();
  if (depth >= max_depth) return emit_at_max_depth && leaf();
  const Point a = mid(p[0], p[1]), b = mid(p[1], p[2]), c = mid(p[2], p[3]);
  const Point d = mid(a, b), e = mid(b, c), center = mid(d, e);
  const double tm = (t0 + t1) * 0.5;
  return subdivide_cubic(std::array{p[0], a, d, center}, depth + 1, max_depth,
                         emit_at_max_depth, is_flat, emit_piece, mid, t0, tm) &&
         subdivide_cubic(std::array{center, e, c, p[3]}, depth + 1, max_depth,
                         emit_at_max_depth, is_flat, emit_piece, mid, tm, t1);
}

}  // namespace vecto::geometry::point_math
