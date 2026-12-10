#include "vecto/core/document.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/deformer_target_animation.hpp"
#include "vecto/core/solid_color.hpp"
#include "animation_track_sampling.hpp"
#include "layer_3d_document.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>

namespace vecto::core {

bool valid_animation_tangents(const AnimationTangents& tangents) noexcept {
  if (!std::isfinite(tangents.incoming) || !std::isfinite(tangents.outgoing))
    return false;
  for (const double weight : {tangents.incoming_weight, tangents.outgoing_weight})
    if (!std::isfinite(weight) || weight < 0.0 || weight > 1.0) return false;
  for (const auto& control : {tangents.incoming_control, tangents.outgoing_control})
    if (control && (!std::isfinite(control->x) || !std::isfinite(control->y) ||
                    control->x < 0.0 || control->x > 2.0)) return false;
  switch (tangents.mode) {
    case AnimationTangentMode::automatic:
      return !tangents.incoming_control && !tangents.outgoing_control &&
          tangents.incoming == 0.0 && tangents.outgoing == 0.0 &&
          tangents.incoming_weight == 1.0 / 3.0 && tangents.outgoing_weight == 1.0 / 3.0;
    case AnimationTangentMode::unified:
      return tangents.incoming == tangents.outgoing;
    case AnimationTangentMode::broken: return true;
  }
  return false;
}

double animation_key_slope(const AnimationTrack& track, std::size_t index,
                           bool incoming) noexcept {
  const auto& keys = track.keys;
  if (index >= keys.size()) return 0.0;
  const auto& tangents = keys[index].tangents;
  if (track.value_type == AnimationValueType::number &&
      tangents.mode != AnimationTangentMode::automatic)
    return incoming ? tangents.incoming : tangents.outgoing;
  if (keys.size() < 2) return 0.0;
  const auto first = index == 0 ? 0 : index - 1;
  const auto last = std::min(index + 1, keys.size() - 1);
  const auto number = [](const AnimationValue& value) {
    if (const auto* v = std::get_if<double>(&value)) return *v;
    if (const auto* v = std::get_if<std::int64_t>(&value)) return static_cast<double>(*v);
    return 0.0;
  };
  return (number(keys[last].value) - number(keys[first].value)) /
      (static_cast<double>(keys[last].frame) - keys[first].frame);
}

double animation_spline_value(const AnimationTrack& track, std::size_t index,
                              double t) noexcept {
  if (index >= track.keys.size() || track.keys.size() - index < 2 || !std::isfinite(t)) return 0.0;
  t = std::clamp(t, 0.0, 1.0);
  const auto& a = track.keys[index];
  const auto& b = track.keys[index + 1];
  const auto number = [](const AnimationValue& value) {
    if (const auto* v = std::get_if<double>(&value)) return *v;
    if (const auto* v = std::get_if<std::int64_t>(&value)) return static_cast<double>(*v);
    return 0.0;
  };
  const double y0 = number(a.value), y3 = number(b.value);
  const double span = static_cast<double>(b.frame) - a.frame;
  const double m0 = animation_key_slope(track, index, false);
  const double m1 = animation_key_slope(track, index + 1, true);
  const double w0 = a.tangents.outgoing_weight, w1 = b.tangents.incoming_weight;
  if (!a.tangents.outgoing_control && !b.tangents.incoming_control &&
      w0 == 1.0 / 3.0 && w1 == 1.0 / 3.0) {
    // Preserve the original arithmetic and fast path for every legacy curve.
    const double t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * y0 + (t3 - 2 * t2 + t) * span * m0 +
        (-2 * t3 + 3 * t2) * y3 + (t3 - t2) * span * m1;
  }
  const auto bezier = [](double u, double p0, double p1, double p2, double p3) {
    const double v = 1 - u;
    return v * v * v * p0 + 3 * v * v * u * p1 + 3 * v * u * u * p2 + u * u * u * p3;
  };
  const auto outgoing = animation_key_control(track, index, false);
  const auto incoming = animation_key_control(track, index + 1, true);
  const double u = animation_spline_parameter(outgoing.x / span, -incoming.x / span, t);
  return bezier(u, y0, y0 + outgoing.y, y3 + incoming.y, y3);
}

std::optional<double> sample_track_authored_derivative(const AnimationTrack& track, double frame) noexcept {
  const auto& keys = track.keys;
  if (!track.enabled || track.value_type != AnimationValueType::number ||
      keys.empty() || !std::isfinite(frame)) return {};
  const auto tail = animation_tail_source(track, frame);
  if (tail) {
    const double span = static_cast<double>(keys[*tail + 1].frame) - keys[*tail].frame;
    const double duration = animation_tail_end(track, *tail) - keys[*tail + 1].frame;
    const double h = std::min(span, duration) * 1e-6;
    if (h <= 0) return {};
    const auto left = sample_track_authored(track, frame - h), center = sample_track_authored(track, frame),
               right_value = sample_track_authored(track, frame + h);
    if (!left || !center || !right_value) return {};
    const double incoming = (std::get<double>(*center) - std::get<double>(*left)) / h;
    const double outgoing = (std::get<double>(*right_value) - std::get<double>(*center)) / h;
    if (std::abs(incoming - outgoing) > 0.01 * std::max({1.0, std::abs(incoming), std::abs(outgoing)})) return {};
    const double derivative = (incoming + outgoing) / 2;
    return std::isfinite(derivative) ? std::optional{derivative} : std::nullopt;
  }
  if (keys.size() < 2 || frame < keys.front().frame || frame > keys.back().frame) return 0.0;
  auto right = std::upper_bound(keys.begin(), keys.end(), frame,
      [](double f, const AnimationKey& key) { return f < key.frame; });
  if (right == keys.end()) right = std::prev(keys.end());
  const auto index = static_cast<std::size_t>(right - keys.begin() - 1);
  const auto& a = keys[index]; const auto& b = keys[index + 1];
  // Check the preceding Step before the outgoing interval's procedure.
  const auto at = std::ranges::lower_bound(keys, frame, {}, &AnimationKey::frame);
  if (at != keys.begin() && at != keys.end() && at->frame == frame) {
    const auto& previous = *std::prev(at);
    if (!previous.procedure && !previous.departure_procedure &&
        previous.interpolation == AnimationInterpolation::step &&
        previous.value != at->value) return {};
  }
  if (a.procedure || a.departure_procedure) {
    const double span = static_cast<double>(b.frame) - a.frame;
    const double t = std::clamp((frame - a.frame) / span, 0.0, 1.0);
    constexpr double h = 1e-6;
    const double lo = std::max(0.0, t - h), hi = std::min(1.0, t + h);
    const auto f = [&](double u) { return sample_animation_transition(a, u); };
    const double center = f(t), left = f(lo), right_value = f(hi);
    if (lo < t && hi > t && std::abs((center - left) / (t - lo) -
                                    (right_value - center) / (hi - t)) > 0.01) return {};
    const double result = (right_value - left) / (hi - lo) *
        ((std::get<double>(b.value) - std::get<double>(a.value)) / span);
    return std::isfinite(result) ? std::optional{result} : std::nullopt;
  }
  if (a.interpolation == AnimationInterpolation::step) return 0.0;
  const double span = static_cast<double>(b.frame) - a.frame;
  const double y0 = std::get<double>(a.value), y3 = std::get<double>(b.value);
  if (a.interpolation == AnimationInterpolation::linear) return (y3 - y0) / span;
  const auto outgoing = animation_key_control(track, index, false);
  const auto incoming = animation_key_control(track, index + 1, true);
  const double x1 = outgoing.x / span, x2 = 1 + incoming.x / span;
  const double y1 = y0 + outgoing.y, y2 = y3 + incoming.y;
  const double u = animation_spline_parameter(x1, 1 - x2, (frame - a.frame) / span), v = 1 - u;
  double dx = 3 * (v * v * x1 + 2 * v * u * (x2 - x1) + u * u * (1 - x2));
  double dy = 3 * (v * v * (y1 - y0) + 2 * v * u * (y2 - y1) + u * u * (y3 - y2));
  if (std::abs(dx) <= 1e-12) {
    if (std::abs(dy) > 1e-12) return {};
    // Zero-length control vectors can still have a finite one-sided limit.
    dx = 6 * (v * (x2 - 2 * x1) + u * (1 - 2 * x2 + x1));
    dy = 6 * (v * (y2 - 2 * y1 + y0) + u * (y3 - 2 * y2 + y1));
    if (std::abs(dx) <= 1e-12) {
      if (std::abs(dy) > 1e-12) return {};
      dx = 6 * (1 - 3 * x2 + 3 * x1);
      dy = 6 * (y3 - 3 * y2 + 3 * y1 - y0);
    }
  }
  if (dx == 0) return {};
  const double result = dy / dx / span;
  return std::isfinite(result) ? std::optional{result} : std::nullopt;
}

bool Document::edit_animation_keys(const std::vector<AnimationKeyEdit>& edits,
                                    bool duplicate,
                                    std::vector<TrackKeyRef>* output,
                                    const Document* gesture_baseline) {
  const Document& source = gesture_baseline ? *gesture_baseline : *this;
  if (source.id() != id()) return false;
  if (edits.empty()) return false;
  struct TrackEdits {
    const AnimationTrack* source{};
    std::unordered_map<Uuid, std::size_t> indices;
    std::unordered_map<Uuid, const AnimationKeyEdit*> selected;
  };
  std::map<std::string, TrackEdits> grouped;
  std::set<std::pair<std::string, std::string>> seen;
  std::vector<std::pair<Uuid, std::string>> colors;  // Edited 3D color tracks.
  // Resolve each track's keys once and validate before touching intent.
  for (const auto& edit : edits) {
    auto [group, inserted] = grouped.try_emplace(edit.key.track.text());
    auto& track_edits = group->second;
    if (inserted) {
      track_edits.source = source.find_container_animation_track(edit.key.track);
      if (!track_edits.source) return false;
      const auto& keys = track_edits.source->keys;
      track_edits.indices.reserve(keys.size());
      for (std::size_t index = 0; index < keys.size(); ++index)
        track_edits.indices.emplace(keys[index].id, index);
    }
    const auto* track = track_edits.source;
    if (!finite_animation_value(edit.value) ||
        !valid_object_blend_key(source, track->owner, track->property, edit.value) ||
        !valid_animation_tangents(edit.tangents) ||
        !std::isfinite(edit.frame) || edit.frame < -1000000000 || edit.frame > 1000000000 ||
        !seen.emplace(edit.key.track.text(), edit.key.key.text()).second)
      return false;
    if (!rendering_color_of(track->property).empty() &&
        std::ranges::find(colors, std::pair{track->owner, track->property}) == colors.end())
      colors.emplace_back(track->owner, track->property);
    if (const auto component = parse_color_component_property(track->property)) {
      const auto* number = std::get_if<double>(&edit.value);
      if (!number || !valid_color_component_value(component->component, *number)) return false;
    }
    if (edit.interpolation && (animation_property_requires_step(track->property) || (!continuous_animation_type(track->value_type) &&
        !(track->value_type == AnimationValueType::integer && animation_property_tweens_integers(track->property)))) &&
        *edit.interpolation != AnimationInterpolation::step) return false;
    if (edit.interpolation && *edit.interpolation != AnimationInterpolation::step &&
        *edit.interpolation != AnimationInterpolation::linear &&
        *edit.interpolation != AnimationInterpolation::spline) return false;
    const bool procedural = (edit.procedure && *edit.procedure) ||
        (edit.departure_procedure && *edit.departure_procedure);
    if (procedural && (track->value_type != AnimationValueType::number ||
        animation_property_requires_step(track->property))) return false;
    for (const auto* profile : {&edit.procedure, &edit.departure_procedure})
      if (*profile && **profile && !valid_animation_procedure(***profile)) return false;
    if (edit.motion_connection && !valid_motion_connection(*edit.motion_connection)) return false;
    const auto key = track_edits.indices.find(edit.key.key);
    if (key == track_edits.indices.end() || track->keys[key->second].value.index() != edit.value.index() ||
        (track->value_type != AnimationValueType::number &&
         edit.tangents.mode != AnimationTangentMode::automatic)) return false;
    track_edits.selected.emplace(edit.key.key, &edit);
  }
  Document candidate = *this;
  candidate.animation_tracks_ = source.animation_tracks_;
  candidate.animation_track_lookup_ = source.animation_track_lookup_;
  candidate.animation_layers_ = source.animation_layers_;
  candidate.composed_animation_tracks_.reset();
  std::vector<KeyMove> moves;
  for (const auto& group : grouped) {
    const auto& track_edits = group.second;
    auto track = std::ranges::find(candidate.mutable_animation_tracks_holding(track_edits.source->id),
                                  track_edits.source->id,
                                  &AnimationTrack::id);
    for (const auto& [id, edit] : track_edits.selected) {
      auto& key = track->keys[track_edits.indices.at(id)];
      key.value = edit->value;
      key.tangents = edit->tangents;
      if (edit->interpolation) key.interpolation = *edit->interpolation;
      if (edit->procedure) key.procedure = *edit->procedure;
      if (edit->departure_procedure) key.departure_procedure = *edit->departure_procedure;
      if (edit->motion_connection) key.motion_connection = *edit->motion_connection;
      moves.push_back({edit->key, edit->frame});
    }
  }
  std::vector<TrackKeyRef> resulting;
  // Validate final curve time below, after restoring duplicated source keys.
  if (!candidate.move_animation_keys_impl(moves, duplicate, &resulting, false)) return false;
  // Duplication changes only the new keys, leaving source values and tangents intact.
  if (duplicate) {
    for (const auto& group : grouped) {
      const auto& track_edits = group.second;
      auto track = std::ranges::find(candidate.mutable_animation_tracks_holding(track_edits.source->id),
                                    track_edits.source->id,
                                    &AnimationTrack::id);
      for (auto& key : track->keys) {
        if (track_edits.selected.contains(key.id))
          key = track_edits.source->keys[track_edits.indices.at(key.id)];
      }
    }
  }
  for (const auto& track : candidate.base_animation_tracks())
    if (!valid_animation_curve_time(track)) return false;
  for (const auto& layer : candidate.animation_layers())
    for (const auto& track : layer.tracks)
      if (!valid_animation_curve_time(track)) return false;
  for (const auto& [owner, property] : colors)
    if (!rendering_colors_fit(candidate, owner, property)) return false;
  if (std::ranges::any_of(edits, [&](const auto& edit) {
        const auto* track = source.find_container_animation_track(edit.key.track);
        return track && (reference_animation_type(track->value_type) || track->property.ends_with(".mask.stage") || deformer_target_channel(track->property));
      }) && (!candidate.finite())) return false;
  *this = std::move(candidate);
  if (output) *output = std::move(resulting);
  return true;
}

}  // namespace vecto::core
