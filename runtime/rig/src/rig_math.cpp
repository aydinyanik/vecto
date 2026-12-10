// Shared rig and constraint math (vecto_runtime_rig). The bodies were moved here from
// Vecto's src/evaluation/rig_pose.cpp, object_constraint_kinds.cpp and
// object_constraint_pass.cpp without changing an operation: Vecto's constraint dump
// (tests/constraint_math_dump.cpp) is bitwise equal before and after the move.

#include "vecto_runtime_rig/rig_math.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto_runtime::rig {

namespace {

// rig_pose.cpp
constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kEpsilon = 1e-9;
// object_constraint_pass.cpp
constexpr double kBlendEpsilon = 1e-12;

Vec2 sub(Vec2 a, Vec2 b) noexcept {
  return {a.x - b.x, a.y - b.y};
}

double length(Vec2 v) noexcept {
  return std::hypot(v.x, v.y);
}

double angle_of(Vec2 v) noexcept {
  return std::atan2(v.y, v.x);
}

// object_constraint_kinds.cpp: degrees of a direction.
double degrees_of(Vec2 direction) noexcept {
  return std::atan2(direction.y, direction.x) * kDegrees;
}

double axis_constant(Axis axis) noexcept {
  switch (axis) {
    case Axis::x_negative:
      return 180;
    case Axis::y_positive:
      return 90;
    case Axis::y_negative:
      return -90;
    default:
      return 0;
  }
}

// The owner-local direction of `axis` relative to its rotation; a mirrored owner's Y axis
// points the other way.
double axis_degrees(Axis axis, bool mirrored) noexcept {
  const double degrees = axis_constant(axis);
  return mirrored && (axis == Axis::y_positive || axis == Axis::y_negative) ? -degrees : degrees;
}

double clamp_between(double value, double a, double b) noexcept {
  return std::clamp(value, std::min(a, b), std::max(a, b));
}

}  // namespace

// --- Frames -------------------------------------------------------------------------

Frame compose(const Frame& parent, const Frame& local) noexcept {
  return {parent.a * local.a + parent.c * local.b,
          parent.b * local.a + parent.d * local.b,
          parent.a * local.c + parent.c * local.d,
          parent.b * local.c + parent.d * local.d,
          parent.a * local.tx + parent.c * local.ty + parent.tx,
          parent.b * local.tx + parent.d * local.ty + parent.ty};
}

std::optional<Frame> inverse(const Frame& value) noexcept {
  const double determinant = value.a * value.d - value.b * value.c;
  if (!std::isfinite(determinant) || std::abs(determinant) <= 1.0e-12) {
    return std::nullopt;
  }
  const double reciprocal = 1.0 / determinant;
  Frame result{value.d * reciprocal, -value.b * reciprocal, -value.c * reciprocal, value.a * reciprocal, 0, 0};
  result.tx = -(result.a * value.tx + result.c * value.ty);
  result.ty = -(result.b * value.tx + result.d * value.ty);
  return result;
}

Vec2 transform_point(const Frame& value, Vec2 point) noexcept {
  return {value.a * point.x + value.c * point.y + value.tx, value.b * point.x + value.d * point.y + value.ty};
}

Frame rotation_about(Vec2 pivot, double radians) noexcept {
  const double c = std::cos(radians);
  const double s = std::sin(radians);
  Frame m{c, s, -s, c, 0, 0};
  m.tx = pivot.x - c * pivot.x + s * pivot.y;
  m.ty = pivot.y - s * pivot.x - c * pivot.y;
  return m;
}

bool similarity(const Frame& m, double& mirror) noexcept {
  const double sx = std::hypot(m.a, m.b);
  const double sy = std::hypot(m.c, m.d);
  if (sx < kEpsilon || sy < kEpsilon) {
    return false;
  }
  mirror = m.a * m.d - m.b * m.c < 0 ? -1 : 1;
  return std::abs(sx - sy) <= 1e-6 * std::max(sx, sy) && std::abs(m.a * m.c + m.b * m.d) <= 1e-6 * sx * sy;
}

double wrap_radians(double radians) noexcept {
  radians = std::remainder(radians, 2 * std::numbers::pi);
  return radians;
}

// --- Bones --------------------------------------------------------------------------

double limited_rotation(const BoneLimit& limit, double degrees) noexcept {
  if (!limit.enabled) {
    return degrees;
  }
  const double low = std::min(limit.minimum, limit.maximum);
  const double high = std::max(limit.minimum, limit.maximum);
  const double centre = limit.rest + (low + high) / 2;
  const double relative = centre - limit.rest + std::remainder(degrees - centre, 360.0);
  return limit.rest + std::clamp(relative, low, high);
}

// --- IK Chain -----------------------------------------------------------------------

Reach soft_reach(const IkSettings& ik, double d, double total) noexcept {
  const double soft = ik.soft_reach * total;
  const double hard = total - soft;
  double reach = d;
  if (soft > kEpsilon && d > hard) {
    reach = hard + soft * (1 - std::exp(-(d - hard) / soft));
  }
  double lambda = 1;
  if (ik.stretch) {
    const double capped = soft > kEpsilon ? reach : std::min(d, total);
    if (capped > kEpsilon) {
      lambda = std::clamp(d / capped, 1.0, ik.max_stretch);
    }
    reach = capped * lambda;
  }
  return {reach, lambda};
}

void two_bone_stretch(const IkSettings& ik, double a, double b, double lambda, double& lambda_root,
                      double& lambda_end) noexcept {
  const double extra = (a + b) * (lambda - 1);
  lambda_root = 1 + extra * (1 - ik.stretch_distribution) / 2 / a;
  lambda_end = 1 + extra * (1 + ik.stretch_distribution) / 2 / b;
}

double two_bone_rest_side(double end_rest, double end_channel, double mirror) noexcept {
  double side = 1;
  // A straight rest falls back to the Direct pose's bend.
  double bend = std::remainder(end_rest, 360.0);
  if (std::abs(bend) <= 1e-6) {
    bend = std::remainder(end_channel, 360.0);
  }
  if (std::abs(bend) > 1e-6) {
    side = (bend > 0 ? -1 : 1) * mirror;
  }
  return side;
}

double bend_target_side(Vec2 to_target, Vec2 to_bend, double side) noexcept {
  const double cross = to_target.x * to_bend.y - to_target.y * to_bend.x;
  if (std::abs(cross) > kEpsilon) {
    side = cross > 0 ? 1 : -1;
  }
  return side;
}

std::optional<double> two_bone_squash(const IkSettings& ik, const BoneLimit& end_limit, Vec2 p0, Vec2 elbow0,
                                      Vec2 tip0, double end_channel, double sign, double side, double reach,
                                      double la, double lb) noexcept {
  if (!(ik.stretch && end_limit.enabled && ik.min_compression < 1 && reach > kEpsilon)) {
    return std::nullopt;
  }
  const double elbow_direct = wrap_radians(angle_of(sub(tip0, elbow0)) - angle_of(sub(elbow0, p0)));
  const double end_direct_rad = end_channel / kDegrees;
  const double offset = elbow_direct - sign * end_direct_rad;
  const double low = std::min(end_limit.minimum, end_limit.maximum);
  const double high = std::max(end_limit.minimum, end_limit.maximum);
  const double bend_a = offset + sign * (end_limit.rest + low) / kDegrees;
  const double bend_b = offset + sign * (end_limit.rest + high) / kDegrees;
  // The elbow turns against `side`; the limit allows at most this much turn.
  const double allowed =
      std::clamp(std::max(-side * wrap_radians(bend_a), -side * wrap_radians(bend_b)), 0.0, std::numbers::pi);
  const double limited_reach = std::sqrt(std::max(0.0, la * la + lb * lb + 2 * la * lb * std::cos(allowed)));
  if (limited_reach > reach && limited_reach > kEpsilon) {
    return std::clamp(reach / limited_reach, ik.min_compression, 1.0);
  }
  return std::nullopt;
}

double two_bone_root_angle(double la, double lb, double reach, double gamma, double side) noexcept {
  const double cos_a = std::clamp((la * la + reach * reach - lb * lb) / (2 * la * std::max(reach, kEpsilon)), -1.0, 1.0);
  return gamma + side * std::acos(cos_a);
}

namespace {

// The even-bend search of one solve (moved from RigPoseSolver::solve_even_bend).
class EvenBendSearch final {
 public:
  EvenBendSearch(const EvenBendChain& chain, double side) : chain_(chain), side_(side), n_(chain.lengths.size()) {}

  double channel(std::size_t i, double theta) const noexcept {
    return even_bend_channel(chain_.limits[i], chain_.sign[i], side_, theta);
  }

  // Root-to-tip vector of the shape at `theta`, with the root Bone along +X.
  Vec2 shape(double theta) const noexcept {
    Vec2 v{};
    double heading = 0;
    for (std::size_t i = 0; i < n_; ++i) {
      if (i > 0) {
        heading += chain_.rest_turn[i] + chain_.sign[i] * (channel(i, theta) - chain_.limits[i].rest) / kDegrees;
      }
      v.x += std::cos(heading) * chain_.lengths[i] * chain_.scale[i];
      v.y += std::sin(heading) * chain_.lengths[i] * chain_.scale[i];
    }
    return v;
  }

  double reach_at(double theta) const noexcept {
    return length(shape(theta));
  }

  static constexpr int kSamples = 128;  // even: theta = 0 (the rest shape) is a sample
  static constexpr double kStep = 2 * std::numbers::pi / kSamples;

  // The straightest shape: the longest reach over the bend range (the rest shape on ties).
  double straightest() const noexcept {
    double best = 0;
    double best_reach = reach_at(0);
    for (int k = 0; k <= kSamples; ++k) {
      const double theta = -std::numbers::pi + k * kStep;
      const double r = reach_at(theta);
      if (r > best_reach + 1e-12) {
        best = theta;
        best_reach = r;
      }
    }
    // Golden-section refinement within one sample of the best.
    double lo = best - kStep;
    double hi = best + kStep;
    constexpr double kGolden = 0.6180339887498949;
    for (int k = 0; k < 40; ++k) {
      const double m1 = hi - kGolden * (hi - lo);
      const double m2 = lo + kGolden * (hi - lo);
      if (reach_at(m1) < reach_at(m2)) {
        lo = m1;
      } else {
        hi = m2;
      }
    }
    const double refined = (lo + hi) / 2;
    return reach_at(refined) > best_reach ? refined : best;
  }

  // Folding further toward `side` shortens the reach until the shortest shape; returns the
  // bend meeting `goal`, or the shortest shape when none does.
  double fold(double from, double goal) const noexcept {
    double previous = from;
    double previous_reach = reach_at(from);
    double best = from;
    double best_reach = previous_reach;
    if (goal >= previous_reach) {
      return from;
    }
    for (double theta = from + kStep; theta <= std::numbers::pi + kStep; theta += kStep) {
      const double r = reach_at(theta);
      if (r <= goal) {
        double lo = previous;
        double hi = theta;
        for (int k = 0; k < 60; ++k) {
          const double m = (lo + hi) / 2;
          (reach_at(m) > goal ? lo : hi) = m;
        }
        return (lo + hi) / 2;
      }
      if (r > previous_reach + 1e-12) {
        break;  // past the shortest shape
      }
      if (r < best_reach) {
        best = theta;
        best_reach = r;
      }
      previous = theta;
      previous_reach = r;
    }
    return best;
  }

 private:
  const EvenBendChain& chain_;
  double side_;
  std::size_t n_;
};

}  // namespace

EvenBend even_bend(const IkSettings& ik, const EvenBendChain& chain, double side, double d) noexcept {
  const auto n = chain.lengths.size();
  const EvenBendSearch search(chain, side);
  double straight = search.straightest();
  const auto [reach, lambda] = soft_reach(ik, d, search.reach_at(straight));
  if (lambda > 1) {
    // Stretch Distribution: -1 root only, 0 even, 1 end only, as shares of the extra length.
    double total = 0;
    for (const auto l : chain.lengths) {
      total += l;
    }
    const double extra = total * (lambda - 1);
    for (std::size_t i = 0; i < n; ++i) {
      const double share = (1 + ik.stretch_distribution * (2.0 * double(i) / double(n - 1) - 1)) / double(n);
      chain.scale[i] = 1 + extra * share / chain.lengths[i];
    }
    straight = search.straightest();
  }
  // Squash past the bend limits: with Stretch on and a limited joint, a target closer than
  // the limited shapes can reach compresses every bone instead.
  bool limited_joint = false;
  for (std::size_t i = 1; i < n; ++i) {
    limited_joint = limited_joint || chain.limits[i].enabled;
  }
  if (ik.stretch && limited_joint && ik.min_compression < 1 && reach > kEpsilon) {
    const double shortest = search.reach_at(search.fold(straight, 0));
    if (shortest > reach && shortest > kEpsilon) {
      const double squash = std::clamp(reach / shortest, ik.min_compression, 1.0);
      for (auto& factor : chain.scale) {
        factor *= squash;
      }
    }
  }
  const double theta = search.fold(straight, reach);
  return {theta, reach, search.shape(theta)};
}

double even_bend_channel(const BoneLimit& limit, double sign, double side, double theta) noexcept {
  return limited_rotation(limit, limit.rest - sign * side * theta * kDegrees);
}

FollowTurn follow_rotation(const BoneLimit& limit, double base, double local_angle, double world_angle, double goal,
                           double sign, double share) noexcept {
  // In the channel's own winding, so baked keys never jump by a turn.
  const double current = base + std::remainder(local_angle - base, 360.0);
  // limited_rotation() wraps about the rest angle; keep the channel's winding.
  const double limit_value = limited_rotation(limit, current + sign * share * std::remainder(goal - world_angle, 360.0));
  const double turned = current + std::remainder(limit_value - current, 360.0);
  return {current, turned};
}

// --- Constraint tags ----------------------------------------------------------------

std::optional<double> aim_rotation(Vec2 from, Vec2 to, Axis axis, bool mirrored) noexcept {
  const Vec2 direction{to.x - from.x, to.y - from.y};
  if (std::hypot(direction.x, direction.y) <= kEpsilon) {
    return std::nullopt;
  }
  return axis_rotation(degrees_of(direction), axis, mirrored);
}

double axis_rotation(double tangent_degrees, Axis axis, bool mirrored) noexcept {
  return std::remainder(tangent_degrees - axis_degrees(axis, mirrored), 360.0);
}

std::optional<Vec2> distance_position(Vec2 owner, Vec2 target, bool keep, double distance, double minimum,
                                      double maximum) noexcept {
  const Vec2 direction{owner.x - target.x, owner.y - target.y};
  const double distance_now = std::hypot(direction.x, direction.y);
  if (distance_now <= kEpsilon) {
    return std::nullopt;
  }
  const double wanted = keep ? distance : clamp_between(distance_now, minimum, maximum);
  return Vec2{target.x + direction.x / distance_now * wanted, target.y + direction.y / distance_now * wanted};
}

Pose limit_pose(const Pose& from, const Channels& mask, const LimitRanges& s, double reference) noexcept {
  auto to = from;
  if (mask.position_x) {
    to.position.x = clamp_between(from.position.x, s.position_x_min, s.position_x_max);
  }
  if (mask.position_y) {
    to.position.y = clamp_between(from.position.y, s.position_y_min, s.position_y_max);
  }
  if (mask.rotation) {
    const double unwrapped = reference + std::remainder(from.rotation - reference, 360.0);
    to.rotation = clamp_between(unwrapped, s.rotation_min, s.rotation_max);
  }
  if (mask.scale_x) {
    to.scale.x = clamp_between(from.scale.x, s.scale_x_min, s.scale_x_max);
  }
  if (mask.scale_y) {
    to.scale.y = clamp_between(from.scale.y, s.scale_y_min, s.scale_y_max);
  }
  return to;
}

double mix(double a, double b, double t) noexcept {
  return a + (b - a) * t;
}

double mix_scale(double a, double b, double t) noexcept {
  if (a * b <= 0 || std::abs(a) <= kBlendEpsilon || std::abs(b) <= kBlendEpsilon) {
    return mix(a, b, t);
  }
  return std::copysign(std::exp(mix(std::log(std::abs(a)), std::log(std::abs(b)), t)), a);
}

Pose blend(std::span<const Candidate> candidates) noexcept {
  double total{};
  for (const auto& candidate : candidates) {
    total += candidate.weight;
  }
  Pose result{{}, 0, {0, 0}};
  const double reference = candidates.front().channels.rotation;
  Vec2 log_scale{};
  Vec2 sign{};
  for (const auto& candidate : candidates) {
    const double w = candidate.weight / total;
    const auto& c = candidate.channels;
    result.position.x += w * c.position.x;
    result.position.y += w * c.position.y;
    result.rotation += w * (reference + std::remainder(c.rotation - reference, 360.0));
    log_scale.x += w * std::log(std::max(std::abs(c.scale.x), kBlendEpsilon));
    log_scale.y += w * std::log(std::max(std::abs(c.scale.y), kBlendEpsilon));
    sign.x += w * (c.scale.x < 0 ? -1 : 1);
    sign.y += w * (c.scale.y < 0 ? -1 : 1);
  }
  result.scale = {std::copysign(std::exp(log_scale.x), sign.x), std::copysign(std::exp(log_scale.y), sign.y)};
  return result;
}

Pose apply_strength(const Pose& from, const Pose& constrained, const Channels& mask, double t, bool history) noexcept {
  Pose to = from;
  if (mask.position_x) {
    to.position.x = mix(from.position.x, constrained.position.x, t);
  }
  if (mask.position_y) {
    to.position.y = mix(from.position.y, constrained.position.y, t);
  }
  // Spring and Delay keep whole turns of their history; the others take the shortest arc.
  if (mask.rotation) {
    to.rotation = from.rotation + t * (history ? constrained.rotation - from.rotation
                                               : std::remainder(constrained.rotation - from.rotation, 360.0));
  }
  if (mask.scale_x) {
    to.scale.x = mix_scale(from.scale.x, constrained.scale.x, t);
  }
  if (mask.scale_y) {
    to.scale.y = mix_scale(from.scale.y, constrained.scale.y, t);
  }
  return to;
}

}  // namespace vecto_runtime::rig
