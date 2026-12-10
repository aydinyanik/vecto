#include "vecto/core/object_motion.hpp"

#include "vecto/core/document_algorithms.hpp"

#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {

constexpr AffineTransform kZero{0, 0, 0, 0, 0, 0};
// Linear-part changes are measured as the displacement of a point this far from the
// pivot, so rotation/scale jumps and translation jumps share one threshold.
constexpr double kReach = 100.0;
// A pose change the one-frame centred difference cannot explain smoothly, in document
// units: below it a jump is visually a fast move, not a teleport.
constexpr double kJump = 2.0;

AffineTransform combine(const AffineTransform& x, const AffineTransform& y, double sx, double sy) noexcept {
  return {sx * x.a + sy * y.a, sx * x.b + sy * y.b, sx * x.c + sy * y.c,
          sx * x.d + sy * y.d, sx * x.tx + sy * y.tx, sx * x.ty + sy * y.ty};
}
double degrees(const AffineTransform& m) noexcept { return std::atan2(m.b, m.a) * 180.0 / std::numbers::pi; }
Point scale_of(const AffineTransform& m) noexcept {
  const double x = std::hypot(m.a, m.b);
  return {x, x > 1e-12 ? (m.a * m.d - m.b * m.c) / x : std::hypot(m.c, m.d)};
}
// Size of a pose difference: pivot displacement plus linear change at kReach.
double change(const AffineTransform& delta, Point origin) noexcept {
  const auto pivot = transform_point(delta, origin);
  return std::hypot(pivot.x, pivot.y) +
      kReach * std::sqrt(delta.a * delta.a + delta.b * delta.b + delta.c * delta.c + delta.d * delta.d);
}
bool finite(const AffineTransform& m) noexcept {
  return std::isfinite(m.a) && std::isfinite(m.b) && std::isfinite(m.c) && std::isfinite(m.d) &&
      std::isfinite(m.tx) && std::isfinite(m.ty);
}

}  // namespace

ObjectMotion stationary_object_motion(AffineTransform world, Point origin) noexcept {
  ObjectMotion result;
  result.world = world;
  result.origin = origin;
  result.rotation = degrees(world);
  result.scale = scale_of(world);
  return result;
}

ObjectMotion object_motion_from_probes(const ObjectMotionProbes& probes) noexcept {
  auto result = stationary_object_motion(probes.world, probes.origin);
  const double h = kMotionProbeFrames * probes.seconds_per_frame;
  const double q = kMotionInnerProbeFrames * probes.seconds_per_frame;
  const auto& [before, inner_before, inner_after, after] = probes.around;
  if (!(h > 0) || !finite(probes.world) || !finite(before) || !finite(after) ||
      !finite(inner_before) || !finite(inner_after)) {
    result.status = ObjectMotionStatus::discontinuous;
    return result;
  }
  // A smooth pose's displacement over the outer window is four times the inner one up
  // to its third derivative; a jump anywhere in the window leaves at least its size.
  const auto outer = combine(after, before, 1, -1);
  const auto excess = combine(outer, combine(inner_after, inner_before, 1, -1), 1, -h / q);
  const double jump = change(excess, probes.origin);
  if (jump > kJump && jump > 0.5 * change(outer, probes.origin)) {
    result.status = ObjectMotionStatus::discontinuous;
    return result;
  }
  // Richardson extrapolation of the half- and eighth-frame centred differences cancels
  // their second-order error (a rotation's chord is shorter than its arc), leaving the
  // derivative exact to fourth order in the probe spacing.
  const double fine = (h / q) * (h / q), weight = 1 / (fine - 1);
  const auto inner = combine(inner_after, inner_before, 1, -1);
  result.rate = combine(combine(inner, kZero, 0.5 / q, 0), combine(outer, kZero, 0.5 / h, 0), fine * weight, -weight);
  const auto second = [&](const AffineTransform& later, const AffineTransform& earlier, double step) {
    return combine(combine(later, probes.world, 1, -2), earlier, 1 / (step * step), 1 / (step * step));
  };
  result.acceleration = combine(second(inner_after, inner_before, q), second(after, before, h), fine * weight, -weight);
  const auto turn = [&](const AffineTransform& later, const AffineTransform& earlier) {
    return std::remainder(degrees(later) - degrees(earlier), 360.0);
  };
  const auto rising = [&](const AffineTransform& later) { return std::remainder(degrees(later) - result.rotation, 360.0); };
  result.angular_velocity = (fine * turn(inner_after, inner_before) / (2 * q) - turn(after, before) / (2 * h)) * weight;
  const auto bend = [&](const AffineTransform& later, const AffineTransform& earlier, double step) {
    return (rising(later) + rising(earlier)) / (step * step);
  };
  result.angular_acceleration = (fine * bend(inner_after, inner_before, q) - bend(after, before, h)) * weight;
  const auto scale_rate = [&](const AffineTransform& later, const AffineTransform& earlier, double step) {
    const auto a = scale_of(later), b = scale_of(earlier);
    return Point{(a.x - b.x) / (2 * step), (a.y - b.y) / (2 * step)};
  };
  const auto fine_scale = scale_rate(inner_after, inner_before, q), coarse_scale = scale_rate(after, before, h);
  result.scale_rate = {(fine * fine_scale.x - coarse_scale.x) * weight, (fine * fine_scale.y - coarse_scale.y) * weight};
  return result;
}

bool object_motion_valid(const ObjectMotion& motion) noexcept {
  return motion.status == ObjectMotionStatus::valid;
}

Point motion_pivot(const ObjectMotion& motion) noexcept { return transform_point(motion.world, motion.origin); }

Point motion_velocity_at(const ObjectMotion& motion, Point point) noexcept {
  const auto inv = inverse(motion.world);
  if (!object_motion_valid(motion) || !inv) return {};
  return transform_point(motion.rate, transform_point(*inv, point));
}

Point motion_acceleration_at(const ObjectMotion& motion, Point point) noexcept {
  const auto inv = inverse(motion.world);
  if (!object_motion_valid(motion) || !inv) return {};
  return transform_point(motion.acceleration, transform_point(*inv, point));
}

Point motion_pivot_velocity(const ObjectMotion& motion) noexcept {
  return object_motion_valid(motion) ? transform_point(motion.rate, motion.origin) : Point{};
}

Point motion_pivot_acceleration(const ObjectMotion& motion) noexcept {
  return object_motion_valid(motion) ? transform_point(motion.acceleration, motion.origin) : Point{};
}

AffineTransform extrapolate_object_motion(const ObjectMotion& motion, double seconds) noexcept {
  if (!object_motion_valid(motion) || seconds == 0) return motion.world;
  const auto pivot = motion_pivot(motion);
  const auto velocity = motion_pivot_velocity(motion), acceleration = motion_pivot_acceleration(motion);
  const Point moved{pivot.x + velocity.x * seconds + 0.5 * acceleration.x * seconds * seconds,
                    pivot.y + velocity.y * seconds + 0.5 * acceleration.y * seconds * seconds};
  const double turn = (motion.angular_velocity * seconds +
                       0.5 * motion.angular_acceleration * seconds * seconds) * std::numbers::pi / 180.0;
  const auto ratio = [&](double scale, double rate) {
    return std::abs(scale) > 1e-12 ? (scale + rate * seconds) / scale : 1.0;
  };
  const double rx = ratio(motion.scale.x, motion.scale_rate.x), ry = ratio(motion.scale.y, motion.scale_rate.y);
  // Local scale about the origin, then the world turn about the pivot and its translation.
  const AffineTransform local{rx, 0, 0, ry, motion.origin.x * (1 - rx), motion.origin.y * (1 - ry)};
  const double c = std::cos(turn), s = std::sin(turn);
  const AffineTransform turned{c, s, -s, c, moved.x - (c * pivot.x - s * pivot.y), moved.y - (s * pivot.x + c * pivot.y)};
  return compose(turned, compose(motion.world, local));
}

}  // namespace vecto::core
