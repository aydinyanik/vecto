#include "vecto/core/animation.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
bool plain_ease(const AnimationProcedure& p) noexcept {
  return p.family <= MotionFamily::circular || p.family == MotionFamily::glide;
}
// Cuts bracket the profile's characteristic motions, not a weighted average of
// the two formulas. They are source-time fractions, independent of graph framing.
double parameter_cut(const AnimationProcedure& p, bool departure) noexcept {
  if (plain_ease(p)) return .5;
  if (elastic_return_crossing(p)) return departure ? std::lerp(p.peak_time, 1.0, .35) : p.peak_time * .5;
  const bool launch = p.direction == MotionDirection::in;
  switch (p.family) {
    case MotionFamily::back: {
      const double s = 1.70158 * p.amount;
      const double peak = 1 - 2 * s / (3 * (s + 1));
      if (p.direction == MotionDirection::out) return departure ? std::lerp(peak, 1.0, .35) : peak * .65;
      return departure ? .8 : .15;
    }
    case MotionFamily::recoil: return departure ? .8 : launch ? .15 : .45;
    case MotionFamily::double_hit: return departure ? .9 : launch ? .1 : .3;
    case MotionFamily::bounce: return departure ? .99 : .01;
    case MotionFamily::elastic: return departure ? .99 : .01;
    case MotionFamily::hold_snap: return departure ? .9 : .1;
    default: return departure ? .85 : .15;
  }
}
double section_cut(const AnimationProcedure& p, bool departure) noexcept {
  const double u = parameter_cut(p, departure), v = 1 - u;
  if (elastic_return_crossing(p)) return u;
  return 3 * v * v * u * p.departure + 3 * v * u * u * (1 - p.arrival) + u * u * u;
}
struct Sections {
  const AnimationProcedure& departure;
  const AnimationProcedure& arrival;
  double a, b, left, right, y0, y1, arrival_base;
  double outgoing(double time) const noexcept {
    const double v = sample_animation_procedure(departure, a * time / left);
    return plain_ease(departure) ? v / sample_animation_procedure(departure, a) * y0 : v;
  }
  double incoming(double time) const noexcept {
    const double u = std::lerp(b, 1.0, (time - right) / (1 - right));
    const double v = sample_animation_procedure(arrival, u);
    return plain_ease(arrival) ? y1 + (v - arrival_base) / (1 - arrival_base) * (1 - y1) : v;
  }
};
Sections sections(const AnimationKey& key) noexcept {
  const auto& d = *key.departure_procedure; const auto& a = *key.procedure;
  const double x0 = section_cut(d, true), x1 = section_cut(a, false);
  const double y0 = plain_ease(d) ? .35 : sample_animation_procedure(d, x0);
  const double base = sample_animation_procedure(a, x1);
  // An ordinary arrival follows the direction left by the outgoing feature:
  // an above-target departure eases down to B, rather than creating a false dip.
  const double y1 = plain_ease(a) ? std::lerp(y0, 1.0, .5) : base;
  return {d, a, x0, x1, key.motion_connection.left, key.motion_connection.right, y0, y1, base};
}
}  // namespace

bool valid_motion_connection(const AnimationMotionConnection& c) noexcept {
  return std::isfinite(c.left) && std::isfinite(c.right) && c.left >= .05 && c.right <= .95 &&
      c.right - c.left >= kMotionConnectionGap - 1e-12;
}
const AnimationProcedure* animation_arrival_profile(const AnimationKey& key) noexcept {
  if (key.procedure) return &*key.procedure;
  return key.departure_procedure ? &*key.departure_procedure : nullptr;
}
double animation_motion_feature_time(const AnimationKey& key, bool departure, double source_time) noexcept {
  if (!key.procedure || !key.departure_procedure) return source_time;
  const double cut = section_cut(departure ? *key.departure_procedure : *key.procedure, departure);
  return departure ? source_time / cut * key.motion_connection.left
      : key.motion_connection.right + (source_time - cut) / (1 - cut) * (1 - key.motion_connection.right);
}
AnimationProcedure animation_effective_tail_profile(const AnimationKey& key) noexcept {
  const auto* profile = animation_arrival_profile(key);
  auto result = profile ? *profile : AnimationProcedure{};
  if (profile && elastic_return_crossing(result))
    result.peak_time = animation_motion_feature_time(key, !key.procedure, result.peak_time);
  return result;
}
double sample_animation_transition(const AnimationKey& key, double t) noexcept {
  const auto* arrival = animation_arrival_profile(key);
  if (!arrival || !std::isfinite(t)) return 0;
  if (t <= 0) return 0;
  if (t >= 1) return 1;
  if (!key.procedure || !key.departure_procedure) return sample_animation_procedure(*arrival, t);
  const auto s = sections(key);
  if (t <= s.left) return s.outgoing(t);
  if (t >= s.right) return s.incoming(t);
  // Only the joining section is a cubic. Match one-sided section tangents; the
  // protected extrema are neither weighted nor clamped by the other preset.
  constexpr double h = 1e-6;
  const double m0 = (3 * s.y0 - 4 * s.outgoing(s.left - h) + s.outgoing(s.left - 2 * h)) / (2 * h);
  const double m1 = (-3 * s.y1 + 4 * s.incoming(s.right + h) - s.incoming(s.right + 2 * h)) / (2 * h);
  const double span = s.right - s.left, u = (t - s.left) / span;
  const double u2 = u * u, u3 = u2 * u;
  return (2 * u3 - 3 * u2 + 1) * s.y0 + (u3 - 2 * u2 + u) * span * m0 +
      (-2 * u3 + 3 * u2) * s.y1 + (u3 - u2) * span * m1;
}
}  // namespace vecto::core
