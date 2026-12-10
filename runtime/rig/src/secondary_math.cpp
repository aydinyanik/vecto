// GAME-021: secondary-motion math (secondary_math.hpp). Moved from Vecto's
// src/evaluation/constraint_secondary_motion.cpp and constraint_spring_chain.cpp without a
// change to any expression; tests/secondary_motion_dump.cpp checks that bit for bit.

#include "vecto_runtime_rig/secondary_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace vecto_runtime::rig {

namespace {

constexpr double kEpsilon = 1e-9;
constexpr double kRadians = std::numbers::pi / 180;
// Numerical guard only: Stretch gives a segment at most this factor either way.
constexpr double kMaximumStretch = 4;

Vec2 sub(Vec2 a, Vec2 b) noexcept {
  return {a.x - b.x, a.y - b.y};
}

Vec2 add(Vec2 a, Vec2 b) noexcept {
  return {a.x + b.x, a.y + b.y};
}

Vec2 scaled(Vec2 a, double s) noexcept {
  return {a.x * s, a.y * s};
}

double length(Vec2 v) noexcept {
  return std::hypot(v.x, v.y);
}

double angle_of(Vec2 v) noexcept {
  return std::atan2(v.y, v.x);
}

Vec2 turned(Vec2 v, double radians) noexcept {
  const double c = std::cos(radians);
  const double s = std::sin(radians);
  return {c * v.x - s * v.y, s * v.x + c * v.y};
}

double blend(double a, double b, double t) noexcept {
  return a + (b - a) * t;
}

bool masked(const Channels& mask, std::size_t channel) noexcept {
  switch (channel) {
    case 0:
      return mask.position_x;
    case 1:
      return mask.position_y;
    case 2:
      return mask.rotation;
    case 3:
      return mask.scale_x;
    default:
      return mask.scale_y;
  }
}

}  // namespace

double secondary_substeps(double seconds, double omega) noexcept {
  return std::clamp(std::max(std::ceil(seconds * kSecondaryRate), std::ceil(seconds * omega / kSecondaryStability)),
                    1.0, 4096.0);
}

double secondary_step_rate(double omega) noexcept {
  return kSecondaryRate * std::max(1.0, std::ceil(omega / (kSecondaryRate * kSecondaryStability)));
}

void spring_substep(double position[5], double velocity[5], const double target[5], const double target_velocity[5],
                    const SpringSettings& settings, double h) noexcept {
  const double omega = settings.omega;
  for (std::size_t c = 0; c < 5; ++c) {
    if (!masked(settings.mask, c)) {
      position[c] = target[c];
      velocity[c] = target_velocity[c];
      continue;
    }
    // A damped oscillator whose dashpot acts on the velocity relative to the target.
    const double acceleration =
        omega * omega * (target[c] - position[c]) - 2 * settings.damping * omega * (velocity[c] - target_velocity[c]);
    velocity[c] += acceleration * h;
    position[c] += velocity[c] * h;
  }
  // Solver-aware limits: clip the deviation and its outward relative velocity, so a held
  // limit stores no hidden energy.
  const double tx = target[0];
  const double ty = target[1];
  if (settings.max_distance > 0 && (settings.mask.position_x || settings.mask.position_y)) {
    const double dx = position[0] - tx;
    const double dy = position[1] - ty;
    const double distance = std::hypot(dx, dy);
    if (distance > settings.max_distance) {
      const double nx = dx / distance;
      const double ny = dy / distance;
      position[0] = tx + nx * settings.max_distance;
      position[1] = ty + ny * settings.max_distance;
      const double outward = (velocity[0] - target_velocity[0]) * nx + (velocity[1] - target_velocity[1]) * ny;
      if (outward > 0) {
        velocity[0] -= outward * nx;
        velocity[1] -= outward * ny;
      }
    }
  }
  if (settings.max_angle > 0 && settings.mask.rotation) {
    const double deviation = position[2] - target[2];
    if (std::abs(deviation) > settings.max_angle) {
      position[2] = target[2] + std::copysign(settings.max_angle, deviation);
      if ((velocity[2] - target_velocity[2]) * deviation > 0) {
        velocity[2] = target_velocity[2];
      }
    }
  }
}

double chain_segments(const ChainSettings& settings, std::span<ChainSegment> segments) noexcept {
  const std::size_t n = segments.size();
  double fastest = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const double t = n > 1 ? double(i) / double(n - 1) : 0;
    ChainSegment& segment = segments[i];
    segment.omega = 2 * std::numbers::pi * blend(settings.frequency_root, settings.frequency_tip, t);
    segment.zeta = blend(settings.damping_root, settings.damping_tip, t);
    segment.gravity = blend(settings.gravity_root, settings.gravity_tip, t);
    segment.limit = blend(settings.max_angle_root, settings.max_angle_tip, t) * kRadians;
    fastest = std::max(fastest, segment.omega);
  }
  return fastest;
}

void spring_chain_substep(std::span<Vec2> joints, std::span<Vec2> velocities, std::span<Vec2> start,
                          std::span<const Vec2> targets, std::span<const ChainSegment> segments,
                          std::span<const double> low, std::span<const double> high, Vec2 down,
                          const ChainSettings& settings, double h) noexcept {
  const std::size_t n = segments.size();
  auto& p = joints;
  auto& v = velocities;
  const auto& q = targets;
  std::copy(p.begin(), p.end(), start.begin());
  // Each joint springs toward the animated segment carried by its simulated parent
  // segment; damping acts on the velocity relative to the parent joint and, with
  // drag, is integrated implicitly so high ratios stay stable.
  for (std::size_t j = 1; j <= n; ++j) {
    const auto s = j - 1;
    const double turn = j == 1 ? 0 : angle_of(sub(start[j - 1], start[j - 2])) - angle_of(sub(q[j - 1], q[j - 2]));
    const auto desired = add(start[j - 1], turned(sub(q[j], q[j - 1]), turn));
    const double w2 = segments[s].omega * segments[s].omega;
    const double c = 2 * segments[s].zeta * segments[s].omega;
    const auto spring = scaled(sub(desired, start[j]), w2);
    const Vec2 force{spring.x + c * v[j - 1].x + segments[s].gravity * down.x,
                     spring.y + c * v[j - 1].y + segments[s].gravity * down.y};
    const double denominator = 1 + h * (c + settings.drag);
    v[j] = {(v[j].x + h * force.x) / denominator, (v[j].y + h * force.y) / denominator};
    p[j] = add(start[j], scaled(v[j], h));
  }
  // Root to tip: the root follows the animation; each segment keeps its length (as
  // far as Stretch allows) and its bend within the limits.
  p[0] = q[0];
  v[0] = scaled(sub(q[0], start[0]), 1 / h);
  for (std::size_t j = 1; j <= n; ++j) {
    const auto s = j - 1;
    const auto animated = sub(q[j], q[j - 1]);
    const double rest = length(animated);
    const double animated_bend = angle_of(animated) - (j == 1 ? 0 : angle_of(sub(q[j - 1], q[j - 2])));
    const double parent = j == 1 ? 0 : angle_of(sub(p[j - 1], p[j - 2]));
    const auto direction = sub(p[j], p[j - 1]);
    const double current = length(direction);
    double deviation =
        current > kEpsilon ? std::remainder(angle_of(direction) - parent - animated_bend, 2 * std::numbers::pi) : 0;
    double lowest = low[s];
    double highest = high[s];
    if (segments[s].limit > 0) {
      lowest = std::max(lowest, -segments[s].limit);
      highest = std::min(highest, segments[s].limit);
    }
    if (lowest <= highest) {
      deviation = std::clamp(deviation, lowest, highest);
    }
    const double heading = parent + animated_bend + deviation;
    const double extent =
        std::clamp(rest + (current - rest) * settings.stretch, rest / kMaximumStretch, rest * kMaximumStretch);
    p[j] = add(p[j - 1], {extent * std::cos(heading), extent * std::sin(heading)});
    v[j] = scaled(sub(p[j], start[j]), 1 / h);
  }
}

void spring_chain_offset(Vec2 joint, Vec2 next_joint, Vec2 target, Vec2 next_target, double& rotation,
                         double& stretch) noexcept {
  const auto simulated = sub(next_joint, joint);
  const auto animated = sub(next_target, target);
  const double rest = length(animated);
  rotation = std::remainder(angle_of(simulated) - angle_of(animated), 2 * std::numbers::pi) / kRadians;
  stretch = rest > kEpsilon ? length(simulated) / rest : 1.0;
}

}  // namespace vecto_runtime::rig
