// Curve Follow (vecto/core/rig_curve_follow.hpp). Moved from src/modifiers/rig_binding_map.cpp
// (GAME-014); tests/rig_curve_follow_dump.cpp holds the numbers bit for bit.
#include "vecto/core/rig_curve_follow.hpp"

#include "vecto/core/portable_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace vecto::core {
namespace {
constexpr double kEpsilon = 1e-9;

Point add(Point a, Point b) noexcept { return {a.x + b.x, a.y + b.y}; }
Point sub(Point a, Point b) noexcept { return {a.x - b.x, a.y - b.y}; }
Point mul(Point a, double s) noexcept { return {a.x * s, a.y * s}; }
// Vecto's build contracted a.x * b.x + a.y * b.y into one multiply-add.
double dot(Point a, Point b) noexcept { return std::fma(a.x, b.x, a.y * b.y); }
// Not std::hypot: the C libraries round it differently. This gives the same bits as the
// Windows library Vecto's reference numbers came from.
double length(Point a) noexcept { return portable::length(a.x, a.y); }
Point unit(Point a, Point fallback) noexcept {
  const double l = length(a);
  return l > kEpsilon ? mul(a, 1 / l) : fallback;
}
Point normal(Point tangent) noexcept { return {-tangent.y, tangent.x}; }

// std::lerp as Vecto computed it (Microsoft's standard library, contraction on): the
// sign-change branch t * b + (1 - t) * a was contracted, the other is the library's own
// multiply-add. The same on every compiler and library.
double lerp(double a, double b, double t) noexcept {
  if (!std::isfinite(t) || !std::isfinite(a) || !std::isfinite(b)) return std::lerp(a, b, t);
  if ((a <= 0 && b >= 0) || (a >= 0 && b <= 0)) return std::fma(t, b, (1 - t) * a);
  if (t == 1) return b;
  const double candidate = std::fma(t, b - a, a);
  if ((t > 1) == (b > a)) {
    if (b > candidate) return b;
  } else if (candidate > b) {
    return b;
  }
  return candidate;
}

// Spine geometry derived from joints and joint extents.
struct SpineView final {
  const RigSpine& spine;
  std::size_t bones() const noexcept { return spine.joints.size() - 1; }
  Point direction(std::size_t bone) const noexcept {
    return unit(sub(spine.joints[bone + 1], spine.joints[bone]), {1, 0});
  }
  // Straight piece of `bone`: from after its start joint to before its end joint.
  Point piece_start(std::size_t bone) const noexcept {
    return add(spine.joints[bone], mul(direction(bone), spine.after[bone]));
  }
  Point piece_end(std::size_t bone) const noexcept {
    return sub(spine.joints[bone + 1], mul(direction(bone), spine.before[bone + 1]));
  }
  // Quadratic joint curve at interior joint `k`.
  std::array<Point, 3> joint_curve(std::size_t k) const noexcept {
    return {sub(spine.joints[k], mul(direction(k - 1), spine.before[k])), spine.joints[k],
            add(spine.joints[k], mul(direction(k), spine.after[k]))};
  }
};

Point quadratic(const std::array<Point, 3>& p, double t) noexcept {
  const double u = 1 - t;
  return add(add(mul(p[0], u * u), mul(p[1], 2 * u * t)), mul(p[2], t * t));
}
Point quadratic_tangent(const std::array<Point, 3>& p, double t) noexcept {
  return mul(add(mul(sub(p[1], p[0]), 1 - t), mul(sub(p[2], p[1]), t)), 2);
}
Point curve_direction(const SpineView& view, std::size_t k, double t) noexcept {
  const auto curve = view.joint_curve(k);
  const Point fallback = unit(add(view.direction(k - 1), view.direction(k)), view.direction(k));
  return unit(quadratic_tangent(curve, t), fallback);
}
double nearest_on_quadratic(const std::array<Point, 3>& p, Point q) noexcept {
  double best = 0, best_distance = std::numeric_limits<double>::infinity();
  for (int i = 0; i <= 8; ++i) {
    const double t = i / 8.0;
    const Point d = sub(quadratic(p, t), q);
    if (const double distance = dot(d, d); distance < best_distance) {
      best = t;
      best_distance = distance;
    }
  }
  const Point second = mul(add(sub(p[2], mul(p[1], 2)), p[0]), 2);
  double t = best;
  for (int i = 0; i < 6; ++i) {
    const Point d = sub(quadratic(p, t), q), first = quadratic_tangent(p, t);
    const double slope = dot(first, first) + dot(d, second);
    if (slope <= kEpsilon) break;
    t = std::clamp(t - dot(d, first) / slope, 0.0, 1.0);
  }
  const Point d = sub(quadratic(p, t), q);
  return dot(d, d) < best_distance ? t : best;
}

// A point's spine coordinates: the piece (straight bone piece or joint curve),
// its parameter (distance along the piece, or curve t) and the signed offset.
using SpineCoordinate = RigCurvePoint;

SpineCoordinate project(const SpineView& view, Point p) noexcept {
  SpineCoordinate best;
  double best_distance = std::numeric_limits<double>::infinity();
  const auto n = view.bones();
  for (std::size_t bone = 0; bone < n; ++bone) {
    const Point a = view.piece_start(bone), direction = view.direction(bone);
    const double extent = length(sub(view.piece_end(bone), a));
    const double low = bone == 0 ? -std::numeric_limits<double>::infinity() : 0.0;
    const double high = bone + 1 == n ? std::numeric_limits<double>::infinity() : extent;
    const double x = std::clamp(dot(sub(p, a), direction), low, high);
    const Point d = sub(p, add(a, mul(direction, x)));
    if (const double distance = dot(d, d); distance < best_distance) {
      best_distance = distance;
      best = {bone, false, x, dot(d, normal(direction))};
    }
  }
  for (std::size_t k = 1; k < n; ++k) {
    const auto curve = view.joint_curve(k);
    const double t = nearest_on_quadratic(curve, p);
    const Point d = sub(p, quadratic(curve, t));
    if (const double distance = dot(d, d); distance < best_distance) {
      best_distance = distance;
      best = {k, true, t, dot(d, normal(curve_direction(view, k, t)))};
    }
  }
  return best;
}

// Point on `view`'s centerline at a coordinate, with its unit tangent.
std::pair<Point, Point> centerline(const SpineView& view, const SpineCoordinate& c, double scale) noexcept {
  if (c.joint) return {quadratic(view.joint_curve(c.index), c.parameter), curve_direction(view, c.index, c.parameter)};
  const Point direction = view.direction(c.index);
  return {add(view.piece_start(c.index), mul(direction, c.parameter * scale)), direction};
}

double rest_length(const RigSpine& rest, std::size_t bone) noexcept {
  return length(sub(rest.joints[bone + 1], rest.joints[bone]));
}
double stretch_of(const RigSpine& rest, const RigSpine& posed, std::size_t bone) noexcept {
  return std::max(length(sub(posed.joints[bone + 1], posed.joints[bone])), kEpsilon) / rest_length(rest, bone);
}
}  // namespace

double rig_width_response(double lambda, double preserve_area, double max_width_change) noexcept {
  if (!(lambda > 0)) return 1;
  const double limit = 1 + max_width_change;
  return std::clamp(std::pow(lambda, -preserve_area), 1 / limit, limit);
}

RigCurveProblem build_rig_curve_follow(std::span<const RigCurveBone> bones, std::span<const Point> posed_joints,
                                       std::span<const RigCurveJoint> joints, double start_width, double end_width,
                                       double influence, RigCurveFollow& out) {
  const auto n = bones.size();
  if (n == 0 || posed_joints.size() != n + 1 || joints.size() != n) return RigCurveProblem::route_changed;
  auto& rest = out.rest;
  auto& posed = out.posed;
  rest.joints.clear();
  for (const auto& bone : bones) rest.joints.push_back(bone.origin);
  const auto& last = bones.back();
  rest.joints.push_back(add(last.origin, {std::cos(last.angle) * last.length, std::sin(last.angle) * last.length}));
  posed.joints.assign(posed_joints.begin(), posed_joints.end());
  rest.start.clear();
  out.width.clear();
  out.total = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const double length_i = rest_length(rest, i);
    if (length_i <= kEpsilon) return RigCurveProblem::zero_length;
    rest.start.push_back(out.total);
    out.total += length_i;
    out.width.push_back(rig_width_response(stretch_of(rest, posed, i), joints[i].preserve_area,
                                           joints[i].max_width_change));
  }
  posed.start.assign(rest.start.begin(), rest.start.end());
  rest.before.assign(n + 1, 0);
  rest.after.assign(n + 1, 0);
  posed.before.assign(n + 1, 0);
  posed.after.assign(n + 1, 0);
  for (std::size_t k = 1; k < n; ++k) {
    // Defined joints keep a small curve so the outer side never opens a gap.
    const double extent = std::max(0.02, 1 - std::clamp(joints[k].sharpness, 0.0, 1.0)) *
        std::min(rest_length(rest, k - 1), rest_length(rest, k));
    const double bias = std::clamp(joints[k].bias, -1.0, 1.0);
    const double before_cap = (k >= 2 ? 0.49 : 0.98) * rest_length(rest, k - 1);
    const double after_cap = (k + 2 <= n ? 0.49 : 0.98) * rest_length(rest, k);
    rest.before[k] = std::min(std::max(extent * (1 - bias), 0.05 * extent), before_cap);
    rest.after[k] = std::min(std::max(extent * (1 + bias), 0.05 * extent), after_cap);
    posed.before[k] = rest.before[k] * stretch_of(rest, posed, k - 1);
    posed.after[k] = rest.after[k] * stretch_of(rest, posed, k);
  }
  out.start_width = start_width;
  out.end_width = end_width;
  out.influence = influence;
  return RigCurveProblem::none;
}

RigCurvePoint locate_rig_curve_follow(Point p, const RigCurveFollow& plan) noexcept {
  if (plan.rest.joints.size() < 2) return {};
  return project(SpineView{plan.rest}, p);
}

Point map_rig_curve_follow(Point p, const RigCurveFollow& plan) noexcept {
  if (plan.rest.joints.size() < 2 || plan.posed.joints.size() != plan.rest.joints.size()) return p;
  return map_located_rig_curve_follow(p, project(SpineView{plan.rest}, p), plan);
}

Point map_located_rig_curve_follow(Point p, const RigCurvePoint& at, const RigCurveFollow& plan) noexcept {
  if (plan.rest.joints.size() < 2 || plan.posed.joints.size() != plan.rest.joints.size()) return p;
  const SpineView rest{plan.rest}, posed{plan.posed};
  const auto n = rest.bones();
  if (at.index >= n || (at.joint && at.index == 0)) return p;
  // Rest parameter along the polyline, for the start/end width taper.
  double s{}, width{};
  if (at.joint) {
    const auto k = at.index;
    s = std::fma(at.parameter, plan.rest.before[k] + plan.rest.after[k], plan.rest.start[k] - plan.rest.before[k]);
    width = lerp(plan.width[k - 1], plan.width[k], at.parameter);
  } else {
    s = plan.rest.start[at.index] + plan.rest.after[at.index] + at.parameter;
    width = plan.width[at.index];
  }
  width *= lerp(plan.start_width, plan.end_width, std::clamp(s / plan.total, 0.0, 1.0));
  double scale = 1;
  if (!at.joint) {
    const double rest_extent = length(sub(rest.piece_end(at.index), rest.piece_start(at.index)));
    const double posed_extent = length(sub(posed.piece_end(at.index), posed.piece_start(at.index)));
    scale = rest_extent > kEpsilon ? posed_extent / rest_extent
        : length(sub(plan.posed.joints[at.index + 1], plan.posed.joints[at.index])) /
          length(sub(plan.rest.joints[at.index + 1], plan.rest.joints[at.index]));
  }
  const auto [centre, tangent] = centerline(posed, at, scale);
  Point out = add(centre, mul(normal(tangent), at.offset * width));
  // The inner side of a bend creases on each adjacent joint's mid line instead of
  // folding past it. A rest point already beyond that line keeps its rest overshoot.
  const auto bone = at.joint ? (at.parameter < 0.5 ? at.index - 1 : at.index) : at.index;
  const auto crease = [&](std::size_t k, bool before_side) {
    const SpineCoordinate mid{k, true, 0.5, 0};
    const auto [posed_mid, posed_tangent] = centerline(posed, mid, 1);
    const auto [rest_mid, rest_tangent] = centerline(rest, mid, 1);
    const double h = dot(sub(out, posed_mid), posed_tangent), h_rest = dot(sub(p, rest_mid), rest_tangent);
    const double allowed = before_side ? std::max(0.0, h_rest) : std::min(0.0, h_rest);
    if (before_side ? h > allowed : h < allowed) out = sub(out, mul(posed_tangent, h - allowed));
  };
  if (bone >= 1) crease(bone, false);
  if (bone + 1 < n) crease(bone + 1, true);
  // Vecto's build contracted p + (out - p) * influence into one multiply-add per axis.
  return {std::fma(out.x - p.x, plan.influence, p.x), std::fma(out.y - p.y, plan.influence, p.y)};
}

}  // namespace vecto::core
