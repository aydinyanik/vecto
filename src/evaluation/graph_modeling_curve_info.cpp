#include "graph_modeling_curve_info.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
using Cubic = std::array<Point, 4>;
using geometry::ArcLengthSegment;
using geometry::ArcLengthSegmentKind;

constexpr double kEpsilon = 1e-9;

Point minus(Point a, Point b) {
  return {a.x - b.x, a.y - b.y};
}
Point scaled(Point a, double factor) {
  return {a.x * factor, a.y * factor};
}
double cross(Point a, Point b) {
  return a.x * b.y - a.y * b.x;
}
double dot(Point a, Point b) {
  return a.x * b.x + a.y * b.y;
}
double length(Point a) {
  return std::hypot(a.x, a.y);
}
Point normalized(Point a) {
  const double size = length(a);
  return size > kEpsilon ? Point{a.x / size, a.y / size} : Point{};
}
bool is_zero(Point a) {
  return length(a) <= kEpsilon;
}

// Direction of travel at the start (t = 0) or end (t = 1), skipping retracted handles.
Point end_direction(const Cubic& c, bool start) {
  if (start) {
    for (const auto& q : {c[1], c[2], c[3]})
      if (!is_zero(minus(q, c[0]))) return normalized(minus(q, c[0]));
  } else {
    for (const auto& q : {c[2], c[1], c[0]})
      if (!is_zero(minus(c[3], q))) return normalized(minus(c[3], q));
  }
  return {};
}

// Signed curvature at an end of a cubic. Zero where the first derivative vanishes.
double end_curvature(const Cubic& c, bool start) {
  const Point first = start ? scaled(minus(c[1], c[0]), 3.) : scaled(minus(c[3], c[2]), 3.);
  const Point second = start
      ? scaled(Point{c[0].x - 2. * c[1].x + c[2].x, c[0].y - 2. * c[1].y + c[2].y}, 6.)
      : scaled(Point{c[1].x - 2. * c[2].x + c[3].x, c[1].y - 2. * c[2].y + c[3].y}, 6.);
  const double speed = length(first);
  if (speed <= kEpsilon) return 0.;
  return cross(first, second) / (speed * speed * speed);
}

Point cubic_point(const Cubic& c, double t) {
  const double u = 1. - t;
  const double a = u * u * u, b = 3. * u * u * t, d = 3. * u * t * t, e = t * t * t;
  return {a * c[0].x + b * c[1].x + d * c[2].x + e * c[3].x, a * c[0].y + b * c[1].y + d * c[2].y + e * c[3].y};
}
Point cubic_derivative(const Cubic& c, double t) {
  const double u = 1. - t;
  const double a = 3. * u * u, b = 6. * u * t, d = 3. * t * t;
  return {a * (c[1].x - c[0].x) + b * (c[2].x - c[1].x) + d * (c[3].x - c[2].x),
      a * (c[1].y - c[0].y) + b * (c[2].y - c[1].y) + d * (c[3].y - c[2].y)};
}

// Green's theorem integrals over one cubic. Five-point Gauss-Legendre is exact here:
// the integrands are polynomials of degree 8 or less.
struct Moments {
  double twice_area{}, x{}, y{};
};
void accumulate(Moments& moments, const Cubic& c) {
  constexpr std::array<double, 5> nodes{
      -0.9061798459386640, -0.5384693101056831, 0., 0.5384693101056831, 0.9061798459386640};
  constexpr std::array<double, 5> weights{
      0.2369268850561891, 0.4786286704993665, 0.5688888888888889, 0.4786286704993665, 0.2369268850561891};
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    const double t = .5 * (nodes[i] + 1.), w = .5 * weights[i];
    const Point p = cubic_point(c, t), d = cubic_derivative(c, t);
    moments.twice_area += w * (p.x * d.y - p.y * d.x);
    moments.x += w * .5 * p.x * p.x * d.y;
    moments.y -= w * .5 * p.y * p.y * d.x;
  }
}

// Exact bounds: the end points plus each axis's derivative roots inside (0, 1).
void include_bounds(Point& low, Point& high, const Cubic& c) {
  const auto include = [&](Point p) {
    low = {std::min(low.x, p.x), std::min(low.y, p.y)};
    high = {std::max(high.x, p.x), std::max(high.y, p.y)};
  };
  include(c[0]);
  include(c[3]);
  for (int axis = 0; axis < 2; ++axis) {
    const auto v = [&](std::size_t i) { return axis ? c[i].y : c[i].x; };
    // B'(t)/3 = a t^2 + b t + k
    const double a = -v(0) + 3. * v(1) - 3. * v(2) + v(3);
    const double b = 2. * (v(0) - 2. * v(1) + v(2));
    const double k = v(1) - v(0);
    std::array<double, 2> roots{-1., -1.};
    if (std::abs(a) <= kEpsilon) {
      if (std::abs(b) > kEpsilon) roots[0] = -k / b;
    } else {
      const double discriminant = b * b - 4. * a * k;
      if (discriminant >= 0.) {
        const double root = std::sqrt(discriminant);
        roots = {(-b + root) / (2. * a), (-b - root) / (2. * a)};
      }
    }
    for (const double t : roots)
      if (t > 0. && t < 1.) include(cubic_point(c, t));
  }
}
} // namespace

GraphAnchorInfo graph_anchor_info(const geometry::ArcLengthContour& contour, std::size_t anchor, Point position) {
  const auto& segments = contour.segments;
  const ArcLengthSegment* incoming = nullptr;
  if (anchor > 0 && anchor - 1 < segments.size()) incoming = &segments[anchor - 1];
  else if (anchor == 0 && contour.closed && !segments.empty()) incoming = &segments.back();
  const ArcLengthSegment* outgoing = anchor < segments.size() ? &segments[anchor] : nullptr;

  GraphAnchorInfo info;
  info.in_handle = incoming && incoming->kind == ArcLengthSegmentKind::cubic ? incoming->cubic[2] : position;
  info.out_handle = outgoing && outgoing->kind == ArcLengthSegmentKind::cubic ? outgoing->cubic[1] : position;

  const Point in = incoming ? end_direction(incoming->cubic, false) : Point{};
  const Point out = outgoing ? end_direction(outgoing->cubic, true) : Point{};
  if (!is_zero(in) && !is_zero(out)) {
    const Point sum{in.x + out.x, in.y + out.y};
    info.tangent = is_zero(sum) ? out : normalized(sum);
    info.turn_angle = std::atan2(cross(in, out), dot(in, out)) * 180. / std::numbers::pi;
  } else {
    info.tangent = is_zero(out) ? in : out;
  }
  info.normal = {-info.tangent.y, info.tangent.x};

  double curvature{};
  int sides{};
  if (incoming) {
    curvature += end_curvature(incoming->cubic, false);
    ++sides;
  }
  if (outgoing) {
    curvature += end_curvature(outgoing->cubic, true);
    ++sides;
  }
  info.curvature = sides ? curvature / sides : 0.;
  return info;
}

GraphShapeInfo graph_shape_info(const geometry::ArcLengthContour& contour, Point start) {
  GraphShapeInfo info;
  if (contour.segments.empty()) {
    info.centroid = info.bounds_min = info.bounds_max = start;
    return info;
  }
  Moments moments;
  Point low = contour.segments.front().cubic[0], high = low;
  for (const auto& segment : contour.segments) {
    accumulate(moments, segment.cubic);
    include_bounds(low, high, segment.cubic);
  }
  // Open contours are measured as if closed by their chord, the way they fill.
  const Point last = contour.segments.back().cubic[3], first = contour.segments.front().cubic[0];
  if (!is_zero(minus(last, first))) accumulate(moments, Cubic{last, last, first, first});

  info.bounds_min = low;
  info.bounds_max = high;
  const double signed_area = .5 * moments.twice_area;
  info.area = std::abs(signed_area);
  // Document space is y-down, so a positive signed area runs clockwise on the canvas.
  info.clockwise = signed_area > 0.;
  info.centroid = std::abs(signed_area) > kEpsilon
      ? Point{moments.x / signed_area, moments.y / signed_area}
      : Point{.5 * (low.x + high.x), .5 * (low.y + high.y)};
  return info;
}
} // namespace vecto::core
