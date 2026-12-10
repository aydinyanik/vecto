#pragma once
#include "vecto/core/animation.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
// Shared by trajectory inspection and explicit baking. Landmarks are probes,
// not a claim that finite samples prove a continuous bound. The caller supplies
// a valid interval index and owns clipping and its sampling budget.
template<class Visit>
void visit_animation_motion_features(const AnimationTrack& track, std::size_t index, Visit&& visit) {
  const auto& key = track.keys[index]; const auto& next = track.keys[index + 1];
  const double span = static_cast<double>(next.frame) - key.frame;
  if (key.procedure && key.departure_procedure) {
    for (const double t : {key.motion_connection.left, key.motion_connection.right,
        std::lerp(key.motion_connection.left, key.motion_connection.right, .25),
        std::lerp(key.motion_connection.left, key.motion_connection.right, .5),
        std::lerp(key.motion_connection.left, key.motion_connection.right, .75)})
      visit(key.frame + span * t, false, t == key.motion_connection.left || t == key.motion_connection.right);
  }
  for (const bool departure : {true, false}) {
    const auto& slot = departure ? key.departure_procedure : key.procedure;
    if (!slot) continue;
    const auto& p = *slot;
    const auto emit_feature = [&](double u, bool impact, bool pin = true) {
      const double v = 1 - u;
      const double source = elastic_return_crossing(p) || (p.departure == 1.0 / 3 && p.arrival == 1.0 / 3)
          ? u : 3 * v * v * u * p.departure + 3 * v * u * u * (1 - p.arrival) + u * u * u;
      const double t = animation_motion_feature_time(key, departure, source);
      if (t <= 0 || t >= 1) return;
      if (key.procedure && key.departure_procedure &&
          (departure ? t > key.motion_connection.left + 1e-12 : t < key.motion_connection.right - 1e-12)) return;
      visit(key.frame + span * t, impact && key.value != next.value, pin);
    };
    const auto variant = [&](double u, bool impact = false, bool pin = true) {
      if (p.direction == MotionDirection::out) emit_feature(u, impact, pin);
      else if (p.direction == MotionDirection::in) emit_feature(1 - u, impact, pin);
      else if (p.direction == MotionDirection::out_in) { emit_feature(u / 2, impact, pin); emit_feature(1 - u / 2, impact, pin); }
      else { emit_feature((1 - u) / 2, impact, pin); emit_feature((1 + u) / 2, impact, pin); }
    };
    if (elastic_return_crossing(p)) { emit_feature(p.peak_time, false); continue; }
    if (p.direction == MotionDirection::in_out || p.direction == MotionDirection::out_in) emit_feature(.5, false);
    switch (p.family) {
      case MotionFamily::back: {
        const double s = 1.70158 * p.amount; variant(1 - 2 * s / (3 * (s + 1))); break;
      }
      case MotionFamily::bounce:
        for (const double u : {1 / 2.75, 2 / 2.75, 2.5 / 2.75}) variant(u, true);
        for (const double u : {1.5 / 2.75, 2.25 / 2.75, 2.625 / 2.75}) variant(u);
        break;
      case MotionFamily::recoil: variant(.45); variant(.68); break;
      case MotionFamily::double_hit: for (const double u : {.30, .45, .64, .78}) variant(u); break;
      case MotionFamily::hold_snap: variant(.3); break;
      case MotionFamily::elastic:
        for (int phase = 1; phase < 16 * p.oscillations; ++phase) variant(phase / (16 * p.oscillations), false, false);
        break;
      default: break;
    }
  }
  const double end = animation_tail_end(track, index);
  if (end > next.frame) {
    visit(end, false, true);
    const auto p = animation_effective_tail_profile(key);
    for (int phase = 1; phase <= 4 * p.oscillations * p.tail; ++phase) {
      const double frame = next.frame + span * phase / (4 * p.oscillations);
      if (frame >= end) break;
      visit(frame, false, false);
    }
  }
}
}  // namespace vecto::core
