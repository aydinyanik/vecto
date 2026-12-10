#include "vecto/geometry/primitive_fit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace vecto::geometry {
namespace {
using core::Point;
constexpr double pi = std::numbers::pi;
struct Candidate {
  FittedPrimitiveKind kind;
  Point center;
  double angle{}, x{0.5}, y{0.5};  // half-extents, normalized source coordinates
  unsigned sides{3};
  bool circle{};
};
double square(double v) { return v * v; }
double segment_distance(Point p, Point a, Point b) {
  const double x = b.x - a.x, y = b.y - a.y;
  const double length = x * x + y * y;
  const double t = length > 1e-20
      ? std::clamp(((p.x - a.x) * x + (p.y - a.y) * y) / length, 0.0, 1.0) : 0.0;
  return square(p.x - a.x - t * x) + square(p.y - a.y - t * y);
}
Point local(Point p, const Candidate& c) {
  const double x = p.x - c.center.x, y = p.y - c.center.y;
  return {x * std::cos(c.angle) + y * std::sin(c.angle),
          -x * std::sin(c.angle) + y * std::cos(c.angle)};
}
Point world(Point p, const Candidate& c) {
  return {c.center.x + p.x * std::cos(c.angle) - p.y * std::sin(c.angle),
          c.center.y + p.x * std::sin(c.angle) + p.y * std::cos(c.angle)};
}
std::vector<Point> vertices(const Candidate& c) {
  if (c.kind == FittedPrimitiveKind::rectangle)
    return {{-c.x, -c.y}, {c.x, -c.y}, {c.x, c.y}, {-c.x, c.y}};
  std::vector<Point> result;
  for (unsigned i = 0; i < c.sides; ++i) {
    const double angle = -pi / 2 + 2 * pi * i / c.sides;
    result.push_back({c.x * std::cos(angle), c.x * std::sin(angle)});
  }
  return result;
}
double boundary_distance(Point p, const Candidate& c, std::span<const Point> polygon) {
  p = local(p, c);
  if (c.kind == FittedPrimitiveKind::line)
    return segment_distance(p, {-c.x, 0}, {c.x, 0});
  if (c.kind == FittedPrimitiveKind::rectangle || c.kind == FittedPrimitiveKind::polygon) {
    double best = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < polygon.size(); ++i)
      best = std::min(best, segment_distance(p, polygon[i], polygon[(i + 1) % polygon.size()]));
    return best;
  }
  if (c.kind == FittedPrimitiveKind::capsule) {
    const double r = std::min(c.x, c.y);
    p = {std::abs(p.x), std::abs(p.y)};
    if (c.x >= c.y) p.x = std::max(0.0, p.x - c.x + r);
    else p.y = std::max(0.0, p.y - c.y + r);
    return square(std::hypot(p.x, p.y) - r);
  }
  // First-order orthogonal ellipse residual (exact for circles), with a
  // bounded denominator at the center. Reverse scoring uses the exact ellipse.
  const double x = p.x / c.x, y = p.y / c.y;
  const double radial = std::hypot(x, y);
  if (radial < 1e-10) return square(std::min(c.x, c.y));
  const double gradient = std::hypot(x / c.x, y / c.y) / radial;
  return square((radial - 1.0) / gradient);
}
Point boundary_point(const Candidate& c, std::span<const Point> polygon, double t) {
  if (c.kind == FittedPrimitiveKind::line) return world({c.x * (2 * t - 1), 0}, c);
  if (c.kind == FittedPrimitiveKind::rectangle || c.kind == FittedPrimitiveKind::polygon) {
    const double segment = t * polygon.size();
    const auto i = static_cast<std::size_t>(segment) % polygon.size();
    const auto a = polygon[i], b = polygon[(i + 1) % polygon.size()];
    const double f = segment - std::floor(segment);
    return world({a.x + f * (b.x - a.x), a.y + f * (b.y - a.y)}, c);
  }
  const double angle = 2 * pi * t;
  if (c.kind == FittedPrimitiveKind::ellipse)
    return world({c.x * std::cos(angle), c.y * std::sin(angle)}, c);
  // Sample the capsule by perimeter, including its straight sides.
  const bool horizontal = c.x >= c.y;
  const double r = std::min(c.x, c.y), half = std::max(c.x, c.y) - r;
  double d = t * (4 * half + 2 * pi * r);
  Point p;
  if (d < 2 * half) p = {-half + d, -r};
  else if ((d -= 2 * half) < pi * r) p = {half + r * std::sin(d / r), -r * std::cos(d / r)};
  else if ((d -= pi * r) < 2 * half) p = {half - d, r};
  else { d -= 2 * half; p = {-half - r * std::sin(d / r), r * std::cos(d / r)}; }
  return world(horizontal ? p : Point{p.y, p.x}, c);
}
double score(const Candidate& c, std::span<const Point> points, bool closed) {
  if (c.x < 0.002 || c.y < 0.002 || c.x > 2 || c.y > 2) return 1e10;
  const auto polygon = vertices(c);
  double forward = 0, reverse = 0;
  for (auto p : points) forward += boundary_distance(p, c, polygon);
  constexpr unsigned count = 40;
  for (unsigned i = 0; i < count; ++i) {
    const auto p = boundary_point(c, polygon, double(i) / (count - (c.kind == FittedPrimitiveKind::line)));
    double best = 1e10;
    const std::size_t segments = points.size() - (closed ? 0 : 1);
    for (std::size_t j = 0; j < segments; ++j)
      best = std::min(best, segment_distance(p, points[j], points[(j + 1) % points.size()]));
    reverse += best;
  }
  return 0.5 * (forward / points.size() + reverse / count);
}
Candidate initial(FittedPrimitiveKind kind, double angle, std::span<const Point> points,
                  unsigned sides = 3, bool circle = false) {
  Candidate c{kind, {}, angle, .5, .5, sides, circle};
  Point lo{1e10, 1e10}, hi{-1e10, -1e10};
  for (auto p : points) {
    p = local(p, c);
    lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
    hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
  }
  c.center = world({(lo.x + hi.x) / 2, (lo.y + hi.y) / 2}, c);
  c.x = std::max(.002, (hi.x - lo.x) / 2);
  c.y = std::max(.002, (hi.y - lo.y) / 2);
  if (kind == FittedPrimitiveKind::polygon) {
    c.center = {};
    c.x = 0;
    for (auto p : points) c.x = std::max(c.x, std::hypot(p.x, p.y));
  }
  if (circle) c.x = c.y = (c.x + c.y) / 2;
  return c;
}
Candidate refine(Candidate c, std::span<const Point> points, bool closed) {
  double best = score(c, points, closed);
  double step = .04, angular_step = pi / 36;
  for (unsigned round = 0; round < 8; ++round) {
    for (unsigned sweep = 0; sweep < 2; ++sweep) for (unsigned field = 0; field < 5; ++field) {
      if (field == 3 && (c.circle || c.kind == FittedPrimitiveKind::polygon || c.kind == FittedPrimitiveKind::line)) continue;
      for (double direction : {-1.0, 1.0}) {
        auto next = c;
        switch (field) {
          case 0: next.center.x += direction * step; break;
          case 1: next.center.y += direction * step; break;
          case 2: next.x += direction * step; if (c.circle) next.y = next.x; break;
          case 3: next.y += direction * step; break;
          case 4: next.angle += direction * angular_step; break;
        }
        const double value = score(next, points, closed);
        if (value < best) { c = next; best = value; }
      }
    }
    step *= .5; angular_step *= .5;
  }
  return c;
}

unsigned polygon_corner_count(std::span<const Point> points) {
  if (points.size() < 16) return 0;
  // Compare chords spanning several samples: individual Pencil segments carry
  // too much hand jitter, while an outline-distance score loses rounded corners.
  const auto window = std::max(std::size_t{2}, points.size() / 32);
  std::array<double, 128> turns{};
  double signed_turn = 0, total_turn = 0;
  std::size_t first = 0;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const auto before = points[(i + points.size() - window) % points.size()];
    const auto after = points[(i + window) % points.size()];
    const Point a{points[i].x - before.x, points[i].y - before.y};
    const Point b{after.x - points[i].x, after.y - points[i].y};
    const double turn = std::atan2(a.x * b.y - a.y * b.x, a.x * b.x + a.y * b.y);
    signed_turn += turn;
    turns[i] = std::abs(turn);
    total_turn += turns[i];
    if (turns[i] < turns[first]) first = i;
  }
  // A native polygon is convex. Require distinct flatter sides between peaks;
  // circles have uniform turning, and ellipses/capsules only two curved regions.
  if (total_turn < 1e-6 || std::abs(signed_turn) < .85 * total_turn) return 0;
  const double mean = total_turn / points.size();
  const double low = .65 * mean, high = 1.3 * mean;
  if (turns[first] >= low) return 0;
  unsigned corners = 0;
  double peak = 0;
  for (std::size_t i = 1; i <= points.size(); ++i) {
    const double turn = turns[(first + i) % points.size()];
    if (turn > low) peak = std::max(peak, turn);
    else if (peak > 0) {
      if (peak < high) return 0;  // Ambiguous curvature, not a reliable side count.
      ++corners;
      peak = 0;
    }
  }
  return corners >= 3 && corners <= 12 ? corners : 0;
}
}  // namespace

std::optional<PrimitiveFit> fit_primitive(std::span<const Point> samples, bool closed) {
  if (samples.size() < 2 || samples.size() > 128) return {};
  Point center{}, lo{1e100, 1e100}, hi{-1e100, -1e100};
  for (auto p : samples) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return {};
    center.x += p.x / samples.size(); center.y += p.y / samples.size();
    lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
    hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
  }
  const double extent = std::max(hi.x - lo.x, hi.y - lo.y);
  if (extent < 1e-6 || !std::isfinite(extent)) return {};
  std::vector<Point> points;
  for (auto p : samples) points.push_back({(p.x - center.x) / extent, (p.y - center.y) / extent});
  // An almost closed Pencil stroke should be eligible for a closed primitive.
  const bool near_closed = closed || std::hypot(points.front().x - points.back().x,
      points.front().y - points.back().y) < .25;
  const auto corners = near_closed ? polygon_corner_count(points) : 0;
  Candidate best{FittedPrimitiveKind::line, {}};
  Candidate corner_match{FittedPrimitiveKind::polygon, {}};
  double best_score = 1e10;
  double corner_score = 1e10;
  const auto consider = [&](FittedPrimitiveKind kind, unsigned sides, bool circle) {
    Candidate candidate{kind, {}};
    double value = 1e10;
    const unsigned angles = circle ? 1 : 36;
    const double period = kind == FittedPrimitiveKind::polygon ? 2 * pi / sides : pi;
    for (unsigned i = 0; i < angles; ++i) {
      const auto next = initial(kind, period * i / angles, points, sides, circle);
      const double next_score = score(next, points, near_closed);
      if (next_score < value) { candidate = next; value = next_score; }
    }
    candidate = refine(candidate, points, near_closed);
    // Prefer a circle to an indistinguishably elliptical/short-capsule fit,
    // and a rectangle to the equivalent square polygon.
    value = score(candidate, points, near_closed) +
        (kind == FittedPrimitiveKind::polygon ? .000002 * sides :
         kind == FittedPrimitiveKind::capsule ? .00002 : circle ? 0 : .000001);
    if (value < best_score) { best = candidate; best_score = value; }
    if (((kind == FittedPrimitiveKind::polygon && sides == corners) ||
         (kind == FittedPrimitiveKind::rectangle && corners == 4)) && value < corner_score) {
      corner_match = candidate;
      corner_score = value;
    }
  };
  if (!closed) consider(FittedPrimitiveKind::line, 3, false);
  if (near_closed) {
    consider(FittedPrimitiveKind::ellipse, 3, true);
    consider(FittedPrimitiveKind::ellipse, 3, false);
    consider(FittedPrimitiveKind::rectangle, 4, false);
    consider(FittedPrimitiveKind::capsule, 3, false);
    for (unsigned sides = 3; sides <= 12; ++sides) consider(FittedPrimitiveKind::polygon, sides, false);
  }
  // Retain a clearly drawn side count even when rounding/unequal sides make an
  // ellipse's boundary residual smaller. Still require a close geometric match
  // (at most 5% of the source extent RMS), not just the right number of corners.
  if (corner_score < square(.05)) { best = corner_match; best_score = corner_score; }
  if (best_score > .025) return {};
  if (best.kind != FittedPrimitiveKind::line && best.kind != FittedPrimitiveKind::polygon && best.x < best.y) {
    std::swap(best.x, best.y);
    best.angle += pi / 2;
  }
  return PrimitiveFit{best.kind,
      {center.x + best.center.x * extent, center.y + best.center.y * extent},
      best.angle * 180 / pi, 2 * best.x * extent, 2 * best.y * extent,
      best.x * extent, best.sides, std::sqrt(best_score)};
}
}  // namespace vecto::geometry
