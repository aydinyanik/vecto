#include "animation_track_sampling.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
double animation_tail_end(const AnimationTrack& track, std::size_t index) noexcept {
  if (index >= track.keys.size() || track.keys.size() - index < 2) return 0;
  const auto& a = track.keys[index];
  const auto& b = track.keys[index + 1];
  const auto* profile = animation_arrival_profile(a);
  if (!profile || !elastic_return_crossing(*profile)) return b.frame;
  // A tail offsets the next interval's underlying ease; both side settings coexist.
  const double requested = b.frame + (static_cast<double>(b.frame) - a.frame) * profile->tail;
  return std::min(requested, index + 2 < track.keys.size()
      ? static_cast<double>(track.keys[index + 2].frame) : 1.0e9);
}

std::optional<std::size_t> animation_tail_source(const AnimationTrack& track, double frame) noexcept {
  if (!track.enabled || track.value_type != AnimationValueType::number ||
      track.keys.size() < 2 || !std::isfinite(frame)) return {};
  const auto after = std::upper_bound(track.keys.begin(), track.keys.end(), frame,
      [](double f, const AnimationKey& key) { return f < key.frame; });
  const auto count = static_cast<std::size_t>(after - track.keys.begin());
  if (count < 2) return {};
  const auto index = count - 2;
  const auto& a = track.keys[index];
  const auto* profile = animation_arrival_profile(a);
  if (!profile || !elastic_return_crossing(*profile) ||
      frame >= animation_tail_end(track, index)) return {};
  return index;
}

std::optional<AnimationValue> sample_track_authored(const AnimationTrack& track, double frame) noexcept {
  return sample_track_authored(track, frame, animation_sampling_rules(track.property));
}

std::optional<AnimationValue> sample_track_authored(const AnimationTrack& track, double frame,
                                                    AnimationSamplingRules rules) noexcept {
  const auto base = sample_track_base(track, frame, rules);
  if (!base) return {};
  const auto source = animation_tail_source(track, frame);
  if (!source) return base;
  const auto& a = track.keys[*source];
  const auto& b = track.keys[*source + 1];
  if (frame == b.frame) return base;  // Authored B is an exact rest-value crossing.
  const double span = static_cast<double>(b.frame) - a.frame;
  const double tail = sample_animation_tail(animation_effective_tail_profile(a), (frame - b.frame) / span,
      (animation_tail_end(track, *source) - b.frame) / span);
  const double value = std::get<double>(*base) +
      (std::get<double>(b.value) - std::get<double>(a.value)) * tail;
  return std::isfinite(value) ? std::optional<AnimationValue>{value} : std::nullopt;
}

std::optional<Point> animation_tail_extremum(const AnimationTrack& track, std::size_t index) noexcept {
  if (!track.enabled || track.value_type != AnimationValueType::number || index >= track.keys.size() ||
      track.keys.size() - index < 2) return {};
  const auto& a = track.keys[index]; const auto& b = track.keys[index + 1];
  const auto* profile = animation_arrival_profile(a);
  if (!profile || !elastic_return_crossing(*profile)) return {};
  const double delta = std::get<double>(b.value) - std::get<double>(a.value);
  if (delta == 0 || profile->amount == 0) return {};
  const double span = static_cast<double>(b.frame) - a.frame;
  const double end = std::min(animation_tail_end(track, index), b.frame + span / profile->oscillations);
  if (end <= b.frame) return {};
  const double sign = delta > 0 ? 1.0 : -1.0;
  const auto value = [&](double frame) {
    const auto sample = sample_track(track, frame);
    return sample ? sign * std::get<double>(*sample) : 0.0;
  };
  // Locate the first actual extremum of the resulting curve, not an invisible
  // parameter guide. A steep underlying interval may have no visible rebound.
  constexpr int steps = 64;
  const double step = (end - b.frame) / steps;
  double previous = value(b.frame), current = value(b.frame + step);
  for (int j = 2; j < steps; ++j) {
    const double frame = b.frame + j * step, next = value(frame);
    if (current < previous && current < next) {
      double lo = frame - 2 * step, hi = frame;
      for (int k = 0; k < 36; ++k) {
        const double x = std::lerp(lo, hi, 1.0 / 3.0), y = std::lerp(lo, hi, 2.0 / 3.0);
        if (value(x) < value(y)) hi = y; else lo = x;
      }
      const double x = (lo + hi) / 2;
      return Point{x, sign * value(x)};
    }
    previous = current; current = next;
  }
  return {};
}
}  // namespace vecto::core
