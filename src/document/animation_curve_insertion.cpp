#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/solid_color.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

Point animation_key_control(const AnimationTrack& track, std::size_t index,
                            bool incoming) noexcept {
  if (index >= track.keys.size() || (incoming ? index == 0 : index + 1 >= track.keys.size())) return {};
  const auto& key = track.keys[index];
  const auto& raw = incoming ? key.tangents.incoming_control : key.tangents.outgoing_control;
  const double span = incoming ? static_cast<double>(track.keys[index - 1].frame) - key.frame
                              : static_cast<double>(track.keys[index + 1].frame) - key.frame;
  const double weight = incoming ? key.tangents.incoming_weight : key.tangents.outgoing_weight;
  if (raw) return {span * raw->x, raw->y};
  return {span * weight, span * weight * animation_key_slope(track, index, incoming)};
}

double animation_spline_parameter(double outgoing, double incoming, double frame) noexcept {
  if (outgoing == 1.0 / 3.0 && incoming == 1.0 / 3.0) return frame;
  double low = 0, high = 1, u = frame;
  for (int iteration = 0; iteration < 56; ++iteration) {
    const double v = 1 - u;
    const double x = 3 * v * v * u * outgoing + 3 * v * u * u * (1 - incoming) + u * u * u;
    if (x == frame) return u;
    if (x < frame) low = u; else high = u;
    u = (low + high) * 0.5;
  }
  return u;
}

bool valid_animation_curve_time(const AnimationTrack& track) noexcept {
  for (std::size_t i = 0; i < track.keys.size(); ++i)
    if (!std::isfinite(track.keys[i].frame) || std::abs(track.keys[i].frame) > 1e9 ||
        (i && track.keys[i].frame - track.keys[i - 1].frame < kAnimationKeyFrameGap)) return false;
  for (std::size_t i = 0; i + 1 < track.keys.size(); ++i) {
    const auto& left = track.keys[i]; const auto& right = track.keys[i + 1];
    if (!left.tangents.outgoing_control && !right.tangents.incoming_control) continue;
    const double a = left.tangents.outgoing_control
        ? left.tangents.outgoing_control->x : left.tangents.outgoing_weight;
    const double b = right.tangents.incoming_control
        ? right.tangents.incoming_control->x : right.tangents.incoming_weight;
    // Time derivative / 3 is a quadratic. Check its endpoints and interior minimum.
    const double quadratic = 3 * (a + b) - 2, linear = 2 * (1 - 2 * a - b);
    if (!std::isfinite(a) || !std::isfinite(b) || a < 0 || b < 0) return false;
    if (quadratic > 0) {
      const double t = -linear / (2 * quadratic);
      if (t > 0 && t < 1 && (quadratic * t + linear) * t + a < -1e-12) return false;
    }
  }
  return true;
}

bool split_animation_track_at(AnimationTrack& track, double frame, const Uuid& key_id) {
  if (!std::isfinite(frame) || std::abs(frame) > 1e9 || track.value_type != AnimationValueType::number ||
      track.keys.size() < 2) return false;
  const AnimationTrack source = track;
  const auto next = std::ranges::upper_bound(source.keys, frame, {}, &AnimationKey::frame);
  if (next == source.keys.begin() || next == source.keys.end()) return false;
  if (next->frame - frame < kAnimationKeyFrameGap || frame - std::prev(next)->frame < kAnimationKeyFrameGap) return false;
  const std::size_t index = static_cast<std::size_t>(next - source.keys.begin() - 1);
  const auto& left = source.keys[index];
  const auto& right = source.keys[index + 1];
  if (left.procedure || left.departure_procedure) return false;  // A formula is not a cubic subdivision.
  const double span = static_cast<double>(right.frame) - left.frame;
  const double t = (static_cast<double>(frame) - left.frame) / span;
  const auto sampled = sample_track(source, frame);
  if (!sampled) return false;
  // Only these neighbors' automatic derivatives would be affected by the new key.
  for (const auto i : {index, index + 1}) {
    auto& tangents = track.keys[i].tangents;
    if (tangents.mode == AnimationTangentMode::automatic) {
      const double slope = animation_key_slope(source, i, false);
      tangents = {AnimationTangentMode::unified, slope, slope};
    }
  }
  AnimationKey inserted{key_id, frame, *sampled, left.interpolation};
  if (left.interpolation == AnimationInterpolation::spline) {
    const double y0 = std::get<double>(left.value), y3 = std::get<double>(right.value);
    const auto out = animation_key_control(source, index, false);
    const auto in = animation_key_control(source, index + 1, true);
    const Point p0{0, y0}, p1{out.x / span, y0 + out.y};
    const Point p2{1 + in.x / span, y3 + in.y}, p3{1, y3};
    const double u = animation_spline_parameter(p1.x, 1 - p2.x, t);
    const auto mix = [u](Point a, Point b) { return Point{std::lerp(a.x, b.x, u), std::lerp(a.y, b.y, u)}; };
    const auto a = mix(p0, p1), b = mix(p1, p2), c = mix(p2, p3);
    const auto d = mix(a, b), e = mix(b, c), point = mix(d, e);
    inserted.value = point.y;
    const double dx = (e.x - d.x) * span;
    const double slope = dx > 1e-15 ? std::clamp((e.y - d.y) / dx, -1e9, 1e9)
                                   : std::copysign(1e9, e.y - d.y);
    inserted.tangents = {AnimationTangentMode::unified, slope, slope};
    const auto assign = [](AnimationTangents& tangents, bool incoming, Point control) {
      // Tiny negative roundoff at stationary time tangents is not negative reach.
      control.x = std::max(0.0, control.x);
      if (incoming) {
        tangents.incoming_control = control;
        tangents.incoming_weight = std::clamp(control.x, 0.0, 1.0);
      } else {
        tangents.outgoing_control = control;
        tangents.outgoing_weight = std::clamp(control.x, 0.0, 1.0);
      }
    };
    assign(track.keys[index].tangents, false, {a.x / t, a.y - y0});
    assign(inserted.tangents, true, {(t - d.x) / t, d.y - point.y});
    assign(inserted.tangents, false, {(e.x - t) / (1 - t), e.y - point.y});
    assign(track.keys[index + 1].tangents, true, {(1 - c.x) / (1 - t), c.y - y3});
  }
  track.keys.insert(track.keys.begin() + static_cast<std::ptrdiff_t>(index) + 1, std::move(inserted));
  if (!valid_animation_curve_time(track) ||
      !std::ranges::all_of(track.keys, [](const auto& key) {
        return valid_animation_tangents(key.tangents) && finite_animation_value(key.value);
      })) {
    track = source;
    return false;
  }
  return true;
}

std::optional<TrackKeyRef> Document::insert_animation_key_preserving_curve(
    const Uuid& id, double frame) {
  const auto* source = find_container_animation_track(id);
  if (!std::isfinite(frame) || std::abs(frame) > 1e9 || !source || !source->enabled ||
      source->value_type != AnimationValueType::number || source->keys.size() < 2) return {};
  const auto existing = std::ranges::find(source->keys, frame, &AnimationKey::frame);
  if (existing != source->keys.end()) return TrackKeyRef{id, existing->id};
  if (const auto tail = animation_tail_source(*source, frame)) {
    // Tail insertion deliberately shortens the procedural continuation. Capture
    // its displayed value; the new key becomes its effective end without baking.
    const auto sampled = sample_track(*source, frame);
    if (!sampled) return {};
    return upsert_stored_animation_key(id, frame, *sampled, source->keys[*tail + 1].interpolation);
  }
  Document candidate = *this;
  auto& track = *std::ranges::find(candidate.mutable_animation_tracks_holding(id), id, &AnimationTrack::id);
  const Uuid key_id = make_uuid_v7();
  if (!split_animation_track_at(track, frame, key_id) ||
      !rendering_colors_fit(candidate, track.owner, track.property)) return {};
  const auto owner = track.owner;
  const bool tracker_channel = bool(tracking_channel_of_address(track.property));
  *this = std::move(candidate);
  mark_animation_changed({owner}, tracker_channel);
  return TrackKeyRef{id, key_id};
}

}  // namespace vecto::core
