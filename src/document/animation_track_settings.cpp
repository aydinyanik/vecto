#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "animation_track_sampling.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
std::string_view animation_extrapolation_name(AnimationExtrapolation mode) noexcept {
  switch (mode) {
    case AnimationExtrapolation::hold: return "hold";
    case AnimationExtrapolation::continue_slope: return "continue";
    case AnimationExtrapolation::repeat: return "repeat";
    case AnimationExtrapolation::offset_repeat: return "offset_repeat";
    case AnimationExtrapolation::oscillate: return "oscillate";
  }
  return {};
}
std::optional<AnimationExtrapolation> parse_animation_extrapolation(std::string_view name) noexcept {
  for (auto mode : {AnimationExtrapolation::hold, AnimationExtrapolation::continue_slope,
                   AnimationExtrapolation::repeat, AnimationExtrapolation::offset_repeat,
                   AnimationExtrapolation::oscillate})
    if (animation_extrapolation_name(mode) == name) return mode;
  return {};
}
bool animation_extrapolation_supported(AnimationValueType type, AnimationExtrapolation mode) noexcept {
  if (animation_extrapolation_name(mode).empty()) return false;
  return type == AnimationValueType::number ||
      (mode != AnimationExtrapolation::continue_slope && mode != AnimationExtrapolation::offset_repeat);
}
bool valid_animation_track_settings(AnimationValueType type, const AnimationTrackSettings& settings) noexcept {
  return animation_extrapolation_supported(type, settings.before) &&
      animation_extrapolation_supported(type, settings.after) &&
      settings.before_repetitions <= 1000000 && settings.after_repetitions <= 1000000;
}

namespace {
struct TrackTime {
  AnimationExtrapolation mode{AnimationExtrapolation::hold};
  double frame{}, offset{}, direction{1};
  bool boundary{}, finite_end{};
};
TrackTime track_time(const AnimationTrack& track, double frame) noexcept {
  TrackTime result; result.frame = frame;
  if (track.keys.size() < 2) return result;
  const double first = track.keys.front().frame, last = track.keys.back().frame;
  if (frame >= first && frame <= last) return result;
  const bool before = frame < first;
  result.mode = before ? track.settings.before : track.settings.after;
  if (result.mode == AnimationExtrapolation::hold) return result;
  if (result.mode == AnimationExtrapolation::continue_slope) {
    result.frame = before ? first : last;
    return result;
  }
  const double span = last - first;
  const auto count = before ? track.settings.before_repetitions : track.settings.after_repetitions;
  const double distance = (before ? first - frame : frame - last) / span;
  const double limited = count ? std::min(distance, double(count)) : distance;
  const double cycle = std::ceil(limited), progress = limited - (cycle - 1);
  const bool reverse = result.mode == AnimationExtrapolation::oscillate && std::fmod(cycle, 2.0) == 1;
  result.frame = before != reverse ? last - progress * span : first + progress * span;
  result.direction = count && distance > count ? 0 : reverse ? -1 : 1;
  result.boundary = progress == 1 && result.direction != 0;
  result.finite_end = count && distance == count;
  if (result.mode == AnimationExtrapolation::offset_repeat && track.value_type == AnimationValueType::number)
    result.offset = (before ? -cycle : cycle) *
        (std::get<double>(track.keys.back().value) - std::get<double>(track.keys.front().value));
  return result;
}
double continuation_slope(const AnimationTrack& track, double endpoint) noexcept {
  return sample_track_authored_derivative(track, endpoint).value_or(0);
}
}  // namespace

namespace {
double numeric_key_value(const AnimationValue& value) noexcept {
  if (const auto* number = std::get_if<double>(&value)) return *number;
  if (const auto* integer = std::get_if<std::int64_t>(&value)) return static_cast<double>(*integer);
  return 0.0;
}
}  // namespace

bool animation_property_tweens_integers(std::string_view property) noexcept {
  return property == kPrimitivePointCount ||
      property == kPrimitiveGridXSegments ||
      property == kPrimitiveGridYSegments;
}

AnimationSamplingRules animation_sampling_rules(std::string_view property) noexcept {
  return {animation_property_requires_step(property), animation_property_tweens_integers(property)};
}

std::optional<AnimationValue> sample_track_base(const AnimationTrack& track,
                                           double frame) noexcept {
  return sample_track_base(track, frame, animation_sampling_rules(track.property));
}

std::optional<AnimationValue> sample_track_base(const AnimationTrack& track, double frame,
                                                AnimationSamplingRules rules) noexcept {
  if (!track.enabled || track.keys.empty() || !std::isfinite(frame))
    return std::nullopt;
  const auto& keys = track.keys;
  if (frame <= keys.front().frame) return keys.front().value;
  if (frame >= keys.back().frame) return keys.back().value;
  const auto right = std::upper_bound(keys.begin(), keys.end(), frame,
      [](double value, const AnimationKey& key) { return value < key.frame; });
  if (right == keys.begin() || right == keys.end()) return {};
  const auto left = std::prev(right);
  if (!std::isfinite(left->frame) || !std::isfinite(right->frame) || right->frame - left->frame < kAnimationKeyFrameGap) return {};
  if (frame == left->frame) return left->value;
  if (rules.step) return left->value;
  if ((left->procedure || left->departure_procedure) && track.value_type == AnimationValueType::number) {
    const double t = (frame - left->frame) / (static_cast<double>(right->frame) - left->frame);
    const double value = std::lerp(std::get<double>(left->value), std::get<double>(right->value),
        sample_animation_transition(*left, t));
    return std::isfinite(value) ? std::optional<AnimationValue>{value} : std::nullopt;
  }
  const bool tweened_integer = track.value_type == AnimationValueType::integer && rules.tween_integers;
  if ((!continuous_animation_type(track.value_type) && !tweened_integer) ||
      left->interpolation == AnimationInterpolation::step)
    return left->value;
  const double span = static_cast<double>(right->frame - left->frame);
  const double t = (frame - left->frame) / span;
  if (track.value_type == AnimationValueType::color) {
    const auto* a = std::get_if<Color>(&left->value);
    const auto* b = std::get_if<Color>(&right->value);
    if (!a || !b || !valid_color(*a) || !valid_color(*b)) return std::nullopt;
    const double progress = left->interpolation == AnimationInterpolation::spline ? t*t*(3-2*t) : t;
    const auto color = interpolate_animation_color(*a,*b,progress,track.color_hue_route);
    return valid_color(color) ? std::optional<AnimationValue>{color} : std::nullopt;
  }
  const double a = numeric_key_value(left->value), b = numeric_key_value(right->value);
  if (left->interpolation == AnimationInterpolation::linear) {
    const double value = a + (b - a) * t;
    if (tweened_integer) return static_cast<std::int64_t>(std::llround(value));
    return value;
  }
  const auto index = static_cast<std::size_t>(left - keys.begin());
  const double value = animation_spline_value(track, index, t);
  if (tweened_integer) return static_cast<std::int64_t>(std::llround(value));
  return value;
}

std::optional<AnimationValue> sample_track(const AnimationTrack& track, double frame) noexcept {
  return sample_track(track, frame, animation_sampling_rules(track.property));
}
std::optional<AnimationValue> sample_track(const AnimationTrack& track, double frame,
                                           AnimationSamplingRules rules) noexcept {
  if (!track.enabled || track.keys.empty() || !std::isfinite(frame)) return {};
  const auto mapped = track_time(track, frame);
  auto value = sample_track_authored(track, mapped.frame, rules);
  if (!value) return {};
  if (auto* number = std::get_if<double>(&*value)) {
    *number += mapped.mode == AnimationExtrapolation::continue_slope
        ? (frame - mapped.frame) * continuation_slope(track, mapped.frame) : mapped.offset;
    if (!std::isfinite(*number)) return {};
  }
  return value;
}
std::optional<double> sample_track_derivative(const AnimationTrack& track, double frame) noexcept {
  if (!track.enabled || track.value_type != AnimationValueType::number ||
      track.keys.empty() || !std::isfinite(frame)) return {};
  const auto mapped = track_time(track, frame);
  if (mapped.mode == AnimationExtrapolation::continue_slope) return continuation_slope(track, mapped.frame);
  if (mapped.direction == 0) return 0;
  if (mapped.finite_end) {
    const auto slope = sample_track_authored_derivative(track, mapped.frame);
    return slope && std::abs(*slope) <= 1e-9 ? std::optional{0.0} : std::nullopt;
  }
  if (mapped.boundary) {
    // Repeat jumps and oscillation cusps do not have a finite two-sided derivative.
    if (mapped.mode == AnimationExtrapolation::repeat && track.keys.front().value != track.keys.back().value) return {};
    const auto first = sample_track_authored_derivative(track, track.keys.front().frame);
    const auto last = sample_track_authored_derivative(track, track.keys.back().frame);
    if (!first || !last) return {};
    if (mapped.mode == AnimationExtrapolation::oscillate) {
      const auto slope = sample_track_authored_derivative(track, mapped.frame);
      if (!slope || std::abs(*slope) > 1e-9) return {};
    } else if (std::abs(*first - *last) > 1e-9) return {};
  }
  const auto slope = sample_track_authored_derivative(track, mapped.frame);
  return slope ? std::optional{*slope * mapped.direction} : std::nullopt;
}

bool Document::set_animation_track_settings(const Uuid& id, const AnimationTrackSettings& settings) {
  const auto* source = find_container_animation_track(id);
  if (!source || !valid_animation_track_settings(source->value_type, settings) ||
      !animation_component_editable(*this, {source->owner, source->property})) return false;
  if (source->settings == settings) return true;
  const auto owners = animation_affected_owners(*this, source->owner);
  const bool tracker_channel = bool(tracking_channel_of_address(source->property));
  auto& tracks = mutable_animation_tracks_holding(id);
  std::ranges::find(tracks, id, &AnimationTrack::id)->settings = settings;
  mark_animation_changed(owners, tracker_channel);
  return true;
}
}  // namespace vecto::core
