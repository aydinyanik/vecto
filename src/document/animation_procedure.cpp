#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
constexpr std::array<std::string_view, 24> families{
    "gentle", "smooth", "strong", "sharp", "extra_sharp", "exponential",
    "circular", "back", "elastic", "bounce", "recoil", "double_hit", "hold_snap",
    "glide", "punch", "flutter", "staircase", "stutter", "rubber_band",
    "pendulum", "heartbeat", "ratchet", "hesitate", "rewind"};
constexpr std::array<std::string_view, 4> directions{"in", "out", "in_out", "out_in"};
double motion_ramp(double t, double start, double end, double a, double b) noexcept {
  const double u = std::clamp((t - start) / (end - start), 0.0, 1.0);
  return std::lerp(a, b, u * u * (3 - 2 * u));
}
double ease_out(const AnimationProcedure& p, double t) noexcept {
  const double u = 1 - t;
  switch (p.family) {
    case MotionFamily::gentle: return std::sin(t * std::numbers::pi / 2);
    case MotionFamily::smooth: return 1 - u * u;
    case MotionFamily::strong: return 1 - u * u * u;
    case MotionFamily::sharp: return 1 - u * u * u * u;
    case MotionFamily::extra_sharp: return 1 - u * u * u * u * u;
    case MotionFamily::exponential: return -std::expm1(-10 * t) / -std::expm1(-10.0);
    case MotionFamily::circular: return std::sqrt(std::max(0.0, 1 - u * u));
    case MotionFamily::back: return 1 + u * u * ((1.70158 * p.amount) * t - u);
    case MotionFamily::elastic: {
      // A compact damped oscillation with exact finite support and flat arrival.
      const double envelope = u * u * std::exp(-3 * t);
      const double spring = 1 - envelope * std::cos(2 * std::numbers::pi * p.oscillations * t);
      const double base = 1 - u * u * u;
      return std::lerp(base, spring, p.amount);
    }
    case MotionFamily::recoil:
      if (t < .45) return motion_ramp(t, 0, .45, 0, 1);
      if (t < .68) return motion_ramp(t, .45, .68, 1, 1 - .28 * p.amount);
      return motion_ramp(t, .68, 1, 1 - .28 * p.amount, 1);
    case MotionFamily::double_hit:
      if (t < .30) return motion_ramp(t, 0, .30, 0, 1);
      if (t < .45) return motion_ramp(t, .30, .45, 1, 1 - .32 * p.amount);
      if (t < .64) return motion_ramp(t, .45, .64, 1 - .32 * p.amount, 1);
      if (t < .78) return motion_ramp(t, .64, .78, 1, 1 - .14 * p.amount);
      return motion_ramp(t, .78, 1, 1 - .14 * p.amount, 1);
    case MotionFamily::hold_snap: return motion_ramp(t, 0, .3, 0, 1);
    case MotionFamily::glide: return 1 - u * std::sqrt(u);
    case MotionFamily::punch:
      if (t < .23) return motion_ramp(t, 0, .23, 0, 1.08);
      if (t < .34) return motion_ramp(t, .23, .34, 1.08, .98);
      return motion_ramp(t, .34, .48, .98, 1);
    case MotionFamily::flutter: {
      if (t < .35) return motion_ramp(t, 0, .35, 0, 1);
      const double phase = (t - .35) / .65;
      const double envelope = phase * (1 - phase) * (1 - phase);
      return 1 + .55 * envelope * std::sin(10 * std::numbers::pi * phase);
    }
    case MotionFamily::staircase: {
      constexpr std::array levels{0.0, .4, .67, .85, .95, 1.0};
      const auto step = std::min(static_cast<std::size_t>(t * 5), levels.size() - 2);
      const double start = static_cast<double>(step) / 5;
      return motion_ramp(t, start, start + .12, levels[step], levels[step + 1]);
    }
    case MotionFamily::stutter:
      if (t < .22) return motion_ramp(t, 0, .12, 0, .42);
      if (t < .45) return motion_ramp(t, .22, .28, .42, .62);
      if (t < .74) return motion_ramp(t, .45, .53, .62, .82);
      if (t < .94) return motion_ramp(t, .74, .82, .82, .94);
      return motion_ramp(t, .94, 1, .94, 1);
    case MotionFamily::rubber_band:
      if (t < .35) return motion_ramp(t, 0, .35, 0, 1.28);
      return motion_ramp(t, .35, 1, 1.28, 1);
    case MotionFamily::pendulum:
      if (t < .28) return motion_ramp(t, 0, .28, 0, 1.32);
      if (t < .56) return motion_ramp(t, .28, .56, 1.32, .84);
      if (t < .80) return motion_ramp(t, .56, .80, .84, 1.06);
      return motion_ramp(t, .80, 1, 1.06, 1);
    case MotionFamily::heartbeat:
      if (t < .26) return motion_ramp(t, 0, .26, 0, 1.16);
      if (t < .34) return motion_ramp(t, .26, .34, 1.16, .88);
      if (t < .42) return motion_ramp(t, .34, .42, .88, 1.09);
      return motion_ramp(t, .42, .52, 1.09, 1);
    case MotionFamily::ratchet: {
      constexpr std::array levels{0.0, .4, .7, .9, 1.0};
      const auto step = std::min(static_cast<std::size_t>(t * 4), levels.size() - 2);
      const double start = static_cast<double>(step) / 4;
      const double peak = levels[step + 1] + .06 / static_cast<double>(step + 1);
      if (t < start + .16) return motion_ramp(t, start, start + .16, levels[step], peak);
      return motion_ramp(t, start + .16, start + .22, peak, levels[step + 1]);
    }
    case MotionFamily::hesitate:
      if (t < .62) return motion_ramp(t, 0, .30, 0, .72);
      return motion_ramp(t, .62, 1, .72, 1);
    case MotionFamily::rewind:
      if (t < .46) return motion_ramp(t, 0, .22, 0, 1);
      if (t < .66) return motion_ramp(t, .46, .66, 1, .12);
      return motion_ramp(t, .66, 1, .12, 1);
    case MotionFamily::bounce: {
      // Piecewise parabolas retain sharp impact times; no auto-smoothing.
      constexpr double n = 7.5625, d = 2.75;
      double bounce;
      if (t < 1 / d) bounce = n * t * t;
      else if (t < 2 / d) { t -= 1.5 / d; bounce = n * t * t + 0.75; }
      else if (t < 2.5 / d) { t -= 2.25 / d; bounce = n * t * t + 0.9375; }
      else { t -= 2.625 / d; bounce = n * t * t + 0.984375; }
      return bounce;
    }
  }
  return t;
}
}  // namespace

std::string_view motion_family_name(MotionFamily family) noexcept {
  const auto i = static_cast<std::size_t>(family);
  return i < families.size() ? families[i] : std::string_view{};
}
std::optional<MotionFamily> parse_motion_family(std::string_view name) noexcept {
  for (std::size_t i = 0; i < families.size(); ++i)
    if (families[i] == name) return static_cast<MotionFamily>(i);
  return {};
}
std::string_view motion_direction_name(MotionDirection direction) noexcept {
  const auto i = static_cast<std::size_t>(direction);
  return i < directions.size() ? directions[i] : std::string_view{};
}
std::optional<MotionDirection> parse_motion_direction(std::string_view name) noexcept {
  for (std::size_t i = 0; i < directions.size(); ++i)
    if (directions[i] == name) return static_cast<MotionDirection>(i);
  return {};
}
bool elastic_return_crossing(const AnimationProcedure& p) noexcept {
  return p.return_crossing && p.family == MotionFamily::elastic && p.direction == MotionDirection::out;
}

double sample_animation_tail(const AnimationProcedure& p, double elapsed, double duration) noexcept {
  if (!elastic_return_crossing(p) || !std::isfinite(elapsed) || !std::isfinite(duration) ||
      elapsed <= 0 || duration <= 0 || elapsed >= duration) return 0;
  const double frequency = std::numbers::pi * p.oscillations;
  const double crossing_slope = -0.45 * p.amount * std::numbers::pi / (2 * (1 - p.peak_time));
  const double s = elapsed / duration;
  const double window = (1 - s * s) * (1 - s * s);
  return crossing_slope * std::sin(frequency * elapsed) / frequency * std::exp(-1.5 * elapsed) * window;
}

bool valid_animation_procedure(const AnimationProcedure& p) noexcept {
  return !motion_family_name(p.family).empty() && !motion_direction_name(p.direction).empty() &&
      std::isfinite(p.departure) && std::isfinite(p.arrival) &&
      p.departure >= 0.01 && p.arrival >= 0.01 && p.departure + p.arrival <= 0.98 &&
      std::isfinite(p.amount) && p.amount >= 0 && p.amount <= 3 &&
      std::isfinite(p.oscillations) && p.oscillations >= 1 && p.oscillations <= 8 &&
      std::isfinite(p.peak_time) && p.peak_time >= 0.1 && p.peak_time <= 0.9 &&
      std::isfinite(p.tail) && p.tail >= 0 && p.tail <= 10;
}
double sample_animation_procedure(const AnimationProcedure& p, double time) noexcept {
  if (!std::isfinite(time)) return 0;
  if (time <= 0) return 0;
  if (time >= 1) return 1;
  if (elastic_return_crossing(p)) {
    const double peak = 1 + 0.45 * p.amount;
    if (time <= p.peak_time)
      return peak * (1 - std::cos(std::numbers::pi * time / p.peak_time)) / 2;
    return 1 + (peak - 1) * std::cos(std::numbers::pi * (time - p.peak_time) / (2 * (1 - p.peak_time)));
  }
  const double t = p.departure == 1.0 / 3.0 && p.arrival == 1.0 / 3.0 ? time
      : animation_spline_parameter(p.departure, p.arrival, time);
  if (p.direction == MotionDirection::out) return ease_out(p, t);
  if (p.direction == MotionDirection::in) return 1 - ease_out(p, 1 - t);
  if (p.direction == MotionDirection::out_in)
    return t < 0.5 ? ease_out(p, 2 * t) / 2 : 1 - ease_out(p, 2 - 2 * t) / 2;
  return t < 0.5 ? (1 - ease_out(p, 1 - 2 * t)) / 2 : (1 + ease_out(p, 2 * t - 1)) / 2;
}

std::vector<TrackKeyRef> procedural_transition_targets(
    const Document& document, const std::vector<TrackKeyRef>& selection) {
  std::vector<TrackKeyRef> result;
  for (const auto& ref : selection) {
    const auto* track = document.find_container_animation_track(ref.track);
    if (!track || !track->enabled || track->value_type != AnimationValueType::number) continue;
    const auto key = std::ranges::find(track->keys, ref.key, &AnimationKey::id);
    if (key == track->keys.end() || std::next(key) == track->keys.end()) continue;
    const auto count = std::ranges::count(selection, ref.track, &TrackKeyRef::track);
    if (count == 1 || std::ranges::find(selection, TrackKeyRef{ref.track, std::next(key)->id}) != selection.end())
      if (std::ranges::find(result, ref) == result.end()) result.push_back(ref);
  }
  return result;
}

std::vector<TrackKeyRef> motion_key_side_targets(const Document& document,
    const std::vector<TrackKeyRef>& selection, MotionKeySide side, bool include_dormant) {
  if (side == MotionKeySide::selected_intervals) return procedural_transition_targets(document, selection);
  std::vector<TrackKeyRef> result;
  const auto add = [&](TrackKeyRef ref) {
    if (std::ranges::find(result, ref) == result.end()) result.push_back(ref);
  };
  for (const auto& ref : selection) {
    const auto* track = document.find_container_animation_track(ref.track);
    if (!track || !track->enabled || track->value_type != AnimationValueType::number) continue;
    const auto key = std::ranges::find(track->keys, ref.key, &AnimationKey::id);
    if (key == track->keys.end()) continue;
    if ((side == MotionKeySide::incoming || side == MotionKeySide::both) && key != track->keys.begin())
      add({ref.track, std::prev(key)->id});
    if ((side == MotionKeySide::outgoing || side == MotionKeySide::both) &&
        (std::next(key) != track->keys.end() || (include_dormant && (key->procedure || key->departure_procedure)))) add(ref);
  }
  return result;
}

std::vector<MotionKeyTarget> motion_key_targets(const Document& document,
    const std::vector<TrackKeyRef>& selection, MotionKeySide side, bool include_dormant) {
  std::vector<MotionKeyTarget> result;
  const auto append = [&](MotionKeySide target_side, bool departure) {
    for (const auto& ref : motion_key_side_targets(document, selection, target_side, include_dormant)) {
      const MotionKeyTarget target{ref, departure};
      if (std::ranges::find(result, target) == result.end()) result.push_back(target);
    }
  };
  if (side == MotionKeySide::selected_intervals) append(side, false);
  else {
    if (side == MotionKeySide::incoming || side == MotionKeySide::both) append(MotionKeySide::incoming, false);
    if (side == MotionKeySide::outgoing || side == MotionKeySide::both) append(MotionKeySide::outgoing, true);
  }
  return result;
}

bool Document::set_animation_procedures(const std::vector<TrackKeyRef>& refs,
                                       std::optional<AnimationProcedure> procedure, bool departure) {
  if (refs.empty() || (procedure && !valid_animation_procedure(*procedure))) return false;
  for (const auto& ref : refs) {
    const auto* track = find_container_animation_track(ref.track);
    if (!track || !track->enabled || animation_property_requires_step(track->property) || track->value_type != AnimationValueType::number ||
        !animation_component_editable(*this, {track->owner, track->property})) return false;
    const auto key = std::ranges::find(track->keys, ref.key, &AnimationKey::id);
    if (key == track->keys.end() || (procedure && std::next(key) == track->keys.end())) return false;
  }
  std::vector<Uuid> owners;
  bool tracker_only = true;
  for (const auto& ref : refs) {
    auto track = std::ranges::find(mutable_animation_tracks_holding(ref.track), ref.track, &AnimationTrack::id);
    auto key = std::ranges::find(track->keys, ref.key, &AnimationKey::id);
    auto& profile = departure ? key->departure_procedure : key->procedure;
    if (profile == procedure) continue;
    profile = procedure;
    tracker_only = tracker_only && tracking_channel_of_address(track->property);
    for (const auto& owner : animation_affected_owners(*this, track->owner))
      if (std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
  }
  if (!owners.empty()) mark_animation_changed(std::move(owners), tracker_only);
  return true;
}
bool Document::set_animation_motion_connection(TrackKeyRef ref, AnimationMotionConnection connection) {
  if (!valid_motion_connection(connection)) return false;
  const auto* track = find_container_animation_track(ref.track);
  if (!track || !track->enabled || animation_property_requires_step(track->property) || track->value_type != AnimationValueType::number ||
      !animation_component_editable(*this, {track->owner, track->property})) return false;
  const auto key = std::ranges::find(track->keys, ref.key, &AnimationKey::id);
  if (key == track->keys.end() || std::next(key) == track->keys.end() ||
      !key->procedure || !key->departure_procedure) return false;
  if (key->motion_connection == connection) return true;
  const auto owner = track->owner;
  const bool tracker_channel = bool(tracking_channel_of_address(track->property));
  auto edited = std::ranges::find(mutable_animation_tracks_holding(ref.track), ref.track, &AnimationTrack::id);
  std::ranges::find(edited->keys, ref.key, &AnimationKey::id)->motion_connection = connection;
  mark_animation_changed(animation_affected_owners(*this, owner), tracker_channel);
  return true;
}
}  // namespace vecto::core
