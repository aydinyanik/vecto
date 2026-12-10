#include "vecto/core/editor_core.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "animation_key_tool_edit.hpp"
#include "../document/tracking_authored_properties.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vecto::core {
namespace {
// A profile played backwards: In and Out exchange and the Bezier time reaches swap
// sides; symmetric directions keep their shape.
std::optional<AnimationProcedure> reversed_procedure(std::optional<AnimationProcedure> profile) {
  if (!profile) return profile;
  if (profile->direction == MotionDirection::in) profile->direction = MotionDirection::out;
  else if (profile->direction == MotionDirection::out) profile->direction = MotionDirection::in;
  std::swap(profile->departure, profile->arrival);
  return profile;
}

std::vector<AnimationKeyEdit> selected_edits(
    const Document& document, const TimelineSelection& selection,
    bool reverse_interpolation = false) {
  std::unordered_map<Uuid, std::unordered_map<Uuid, std::size_t>> selected;
  for (std::size_t index = 0; index < selection.keys.size(); ++index) {
    const auto& ref = selection.keys[index];
    if (!selected[ref.track].emplace(ref.key, index).second) return {};
  }
  std::vector<AnimationKeyEdit> edits(selection.keys.size());
  for (const auto& [id, indices] : selected) {
    const auto* track = document.find_container_animation_track(id);
    if (!track) return {};
    std::size_t found = 0;
    const AnimationKey* previous = nullptr;
    for (const auto& key : track->keys) {
      const auto index = indices.find(key.id);
      if (index == indices.end()) {
        previous = nullptr;
        continue;
      }
      auto& edit = edits[index->second];
      edit = {selection.keys[index->second], key.frame, key.value, key.tangents};
      // Interpolation belongs to the outgoing interval. Reflect only intervals
      // within a contiguous selected run; retain the mode at its boundary.
      if (reverse_interpolation && previous) {
        edit.interpolation = previous->interpolation;
        // Its procedural profiles reverse with it: the departure side becomes the
        // arrival side, and the connection between them mirrors (CORE-015).
        edit.procedure = reversed_procedure(previous->departure_procedure);
        edit.departure_procedure = reversed_procedure(previous->procedure);
        edit.motion_connection = AnimationMotionConnection{1 - previous->motion_connection.right,
                                                           1 - previous->motion_connection.left};
      }
      previous = &key;
      ++found;
    }
    if (found != indices.size()) return {};
  }
  return edits;
}

// Every targeted track must be editable before any key changes, so a selection
// mixing locked and unlocked owners is refused as a whole.
const char* keys_lock_text(const Document& document, const std::vector<TrackKeyRef>& keys) {
  for (const auto& ref : keys) {
    const auto* track = document.find_container_animation_track(ref.track);
    if (!track) continue;
    if (const auto* locked = timeline_key_lock_text(document, {track->owner, track->property})) return locked;
  }
  return nullptr;
}
}  // namespace

ActionResult TimelineCommands::stream_selected_key_tool(AnimationKeyTool tool, const AnimationKeyToolOptions& options) {
  if (!editor_.session_.transaction || !editor_.session_.transaction->key_selection)
    return {false, "Curve tools require a key transaction"};
  Document candidate = editor_.session_.document;
  std::vector<TrackKeyRef> retained;
  const auto result = apply_animation_key_tool(candidate, editor_.session_.transaction->before.document,
      editor_.session_.transaction->key_selection->keys, tool, options, retained);
  if (!result.ok) return result;
  editor_.session_.document = std::move(candidate);
  editor_.timeline_.timeline_selection = *editor_.session_.transaction->key_selection;
  editor_.timeline_.timeline_selection.keys = std::move(retained);
  editor_.timeline_.timeline_selection.primary_key = editor_.timeline_.timeline_selection.keys.empty()
      ? std::nullopt : std::optional{editor_.timeline_.timeline_selection.keys.back()};
  editor_.evaluate();
  return {true, {}};
}

ActionResult TimelineCommands::evenly_space_selected_keys() {
  if (editor_.session_.transaction) return {false, "Finish the active gesture first"};
  if (const auto* locked = keys_lock_text(editor_.session_.document, editor_.timeline_.timeline_selection.keys))
    return {false, locked};
  auto edits = selected_edits(editor_.session_.document, editor_.timeline_.timeline_selection);
  std::vector<double> columns;
  for (const auto& edit : edits) columns.push_back(edit.frame);
  std::ranges::sort(columns);
  columns.erase(std::unique(columns.begin(), columns.end()), columns.end());
  if (columns.size() < 3) return {false, "Select at least three distinct key times"};
  for (auto& edit : edits) {
    const auto index = std::ranges::lower_bound(columns, edit.frame) - columns.begin();
    edit.frame = std::lerp(columns.front(), columns.back(), double(index) / double(columns.size() - 1));
  }
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.edit_animation_keys(edits)) return {false, "Key spacing rejected without mutation"};
  editor_.evaluate();
  if (editor_.session_.document != before.document) editor_.push_history("Evenly Space Keys", before);
  return {true, {}};
}

ActionResult TimelineCommands::mirror_selected_keys() {
  if (editor_.session_.transaction) return {false, "Finish the active gesture first"};
  if (const auto* locked = keys_lock_text(editor_.session_.document, editor_.timeline_.timeline_selection.keys))
    return {false, locked};
  auto edits = selected_edits(editor_.session_.document, editor_.timeline_.timeline_selection, true);
  if (edits.size() != editor_.timeline_.timeline_selection.keys.size() || editor_.timeline_.timeline_selection.keys.size() +
      editor_.timeline_.timeline_selection.exposures.size() == 0) return {false, "Select valid keys first"};
  // Keys and exposures reverse together across their shared span of frames.
  const auto span = editor_.drawing_layers.timing_selection_span();
  if (!span) return {false, "Select valid keys first"};
  const double start = span->first, end = span->second;
  if (start == end) return {true, {}};
  for (auto& edit : edits) {
    edit.frame = start + (end - edit.frame);
    auto& tangents = edit.tangents;
    std::swap(tangents.incoming, tangents.outgoing);
    tangents.incoming = -tangents.incoming;
    tangents.outgoing = -tangents.outgoing;
    std::swap(tangents.incoming_weight, tangents.outgoing_weight);
    // Exact controls store positive time reach and signed value offset. Swapping
    // their sides reflects time; their value offsets remain unchanged.
    std::swap(tangents.incoming_control, tangents.outgoing_control);
  }
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  if (!edits.empty() && !candidate.edit_animation_keys(edits))
    return {false, "Key mirroring rejected without mutation"};
  std::string refusal;
  const auto exposures = editor_.drawing_layers.place_selected_exposures(candidate, editor_.session_.document, editor_.timeline_.timeline_selection.exposures,
                                                  std::llround(start + end) + 1, true, false, &refusal);
  if (!exposures) return {false, refusal.empty() ? std::string("The exposures cannot be reversed") : refusal};
  editor_.session_.document = std::move(candidate);
  editor_.timeline_.timeline_selection.exposures = *exposures;
  editor_.evaluate();
  if (editor_.session_.document != before.document) editor_.push_history("Mirror Keys", before);
  return {true, {}};
}

ActionResult TimelineCommands::insert_curve_key(const Uuid& track, double frame) {
  if (editor_.session_.transaction) return {false, "Finish the active gesture first"};
  if (const auto* t = editor_.session_.document.find_container_animation_track(track)) {
    if (const auto* locked = timeline_key_lock_text(editor_.session_.document, {t->owner, t->property}))
      return {false, locked};
  }
  // Playback bounds constrain transport, not authored keys (including baked tails).
  const auto before = editor_.snapshot();
  const auto inserted = editor_.session_.document.insert_animation_key_preserving_curve(track, frame);
  if (!inserted) return {false, "Insert between numeric keys; remove procedural motion before adding ordinary keys inside its interval"};
  const auto result = select_timeline_key(*inserted);
  if (!result.ok) { editor_.restore(before); return result; }
  editor_.evaluate();
  if (editor_.session_.document != before.document) editor_.push_history("Insert Curve Key", before);
  return {true, {}};
}

ActionResult TimelineCommands::begin_key_transaction(std::string label, const std::vector<TrackKeyRef>& targets) {
  auto selection = editor_.timeline_.timeline_selection;
  if (!targets.empty()) selection.keys = targets;
  if ((selection.keys.empty() && selection.exposures.empty()) ||
      selected_edits(editor_.session_.document, selection).size() != selection.keys.size())
    return {false, "Select valid keys first"};
  if (const auto* locked = keys_lock_text(editor_.session_.document, selection.keys)) return {false, locked};
  const auto result = editor_.session.begin_transaction(std::move(label));
  if (result.ok) {
    editor_.session_.transaction->key_selection = std::move(selection);
    editor_.session_.transaction->explicit_key_targets = !targets.empty();
  }
  return result;
}

ActionResult TimelineCommands::insert_timeline_key(const Uuid& id, double frame) {
  if (editor_.session_.transaction) return {false, "Finish the active gesture first"};
  const auto* track = editor_.session_.document.find_container_animation_track(id);
  if (track) {
    if (const auto* locked = timeline_key_lock_text(editor_.session_.document, {track->owner, track->property}))
      return {false, locked};
  }
  if (!track || !std::isfinite(frame) || std::abs(frame) > 1e9 ||
      !animation_component_editable(editor_.session_.document, {track->owner, track->property}))
    return {false, "Select an editable animation track and a valid frame"};
  if (track->enabled && track->value_type == AnimationValueType::number &&
      track->keys.size() >= 2 && frame > track->keys.front().frame && frame < track->keys.back().frame)
    return insert_curve_key(id, frame);
  auto value = animation_base_value(editor_.session_.document, track->owner, track->property);
  if (track->enabled) if (auto sampled = sample_track(*track, frame)) value = sampled;
  if (!value) return {false, "This track has no keyable value"};
  const auto before = editor_.snapshot();
  const auto inserted = editor_.session_.document.upsert_stored_animation_key(track->id, frame, *value,
      continuous_animation_type(track->value_type) ? editor_.timeline_.default_interpolation : AnimationInterpolation::step);
  if (!inserted) return {false, "Key insertion rejected without mutation"};
  const auto result = select_timeline_key(*inserted);
  if (!result.ok) { editor_.restore(before); return result; }
  editor_.evaluate();
  if (editor_.session_.document != before.document) editor_.push_history("Insert Timeline Key", before);
  return {true, {}};
}

ActionResult TimelineCommands::stream_selected_key_transform(double frame_delta,
                                                             double value_delta, bool duplicate) {
  if (!editor_.session_.transaction || !editor_.session_.transaction->key_selection)
    return {false, "Key edits require a key transaction"};
  if (!std::isfinite(frame_delta) || !std::isfinite(value_delta)) return {false, "Key values must be finite"};
  auto edits = selected_edits(editor_.session_.transaction->before.document, *editor_.session_.transaction->key_selection);
  for (auto& edit : edits) {
    edit.frame += frame_delta;
    if (auto* value = std::get_if<double>(&edit.value); value && value_delta != 0.0) {
      *value += value_delta;
      if (!std::isfinite(*value)) return {false, "Key values must be finite"};
      const auto* track = editor_.session_.transaction->before.document.find_container_animation_track(edit.key.track);
      const auto binding = track ? bind_authored_property(track->property) : PropertyBinding{};
      if (!binding) return {false, "Key edit requires an authored property"};
      // Bound each key independently so a drag continues at a property's limit.
      *value = std::clamp(*value, binding.property->minimum, binding.property->maximum);
    } else if (value_delta != 0.0) {
      return {false, "Value dragging requires numeric keys"};
    }
  }
  Document candidate = editor_.session_.document;
  std::vector<TrackKeyRef> resulting;
  if (!edits.empty() && !candidate.edit_animation_keys(edits, duplicate, &resulting, &editor_.session_.transaction->before.document))
    return {false, "Key edit rejected without mutation"};
  // Selected exposures move by whole frames with the keys, from the gesture's
  // start; explicit targets (track scaling) retime keys only.
  std::string refusal;
  const auto exposures = editor_.session_.transaction->explicit_key_targets ? std::optional{editor_.session_.transaction->key_selection->exposures}
      : editor_.drawing_layers.place_selected_exposures(candidate, editor_.session_.transaction->before.document,
                                 editor_.session_.transaction->key_selection->exposures, std::llround(frame_delta), false, duplicate,
                                 &refusal);
  if (!exposures) return {false, refusal.empty() ? std::string("The exposures cannot move there") : refusal};
  editor_.session_.document = std::move(candidate);
  editor_.timeline_.timeline_selection = *editor_.session_.transaction->key_selection;
  editor_.timeline_.timeline_selection.keys = std::move(resulting);
  editor_.timeline_.timeline_selection.exposures = *exposures;
  editor_.timeline_.timeline_selection.primary_key = editor_.timeline_.timeline_selection.keys.empty()
      ? std::nullopt : std::optional{editor_.timeline_.timeline_selection.keys.back()};
  editor_.evaluate();
  return {true, {}};
}

ActionResult TimelineCommands::stream_selected_key_retime(double pivot, double scale, double offset, bool duplicate) {
  if (!editor_.session_.transaction || !editor_.session_.transaction->key_selection) return {false, "Retime requires a key gesture"};
  std::vector<AnimationTrackRetime> transforms;
  for (const auto& ref : editor_.session_.transaction->key_selection->keys)
    if (std::ranges::find(transforms, ref.track, &AnimationTrackRetime::track) == transforms.end())
      transforms.push_back({ref.track, pivot, scale, offset});
  return stream_selected_key_retime(transforms, duplicate);
}

ActionResult TimelineCommands::stream_selected_key_retime(const std::vector<AnimationTrackRetime>& transforms, bool duplicate) {
  if (!editor_.session_.transaction || !editor_.session_.transaction->key_selection) return {false, "Retime requires a key gesture"};
  for (const auto& transform : transforms)
    if (!std::isfinite(transform.pivot) || !std::isfinite(transform.scale) ||
        !std::isfinite(transform.offset) || transform.scale <= 0)
      return {false, "Retime requires a positive finite scale"};
  auto edits = selected_edits(editor_.session_.transaction->before.document, *editor_.session_.transaction->key_selection);
  for (auto& edit : edits) {
    const auto transform = std::ranges::find(transforms, edit.key.track, &AnimationTrackRetime::track);
    if (transform == transforms.end()) return {false, "Retime requires a transform for every selected track"};
    // A separate statement keeps the product unfused, so FMA targets (Windows x86-64-v3)
    // land the scaled ends on the same frames as other builds.
    const double scaled = (edit.frame - transform->pivot) * transform->scale;
    edit.frame = transform->pivot + scaled + transform->offset;
    if (edit.tangents.mode != AnimationTangentMode::automatic) {
      edit.tangents.incoming /= transform->scale; edit.tangents.outgoing /= transform->scale;
    }
  }
  Document candidate = editor_.session_.document;
  std::vector<TrackKeyRef> resulting;
  if (!candidate.edit_animation_keys(edits, duplicate, &resulting, &editor_.session_.transaction->before.document))
    return {false, "Key retiming rejected without mutation"};
  editor_.session_.document = std::move(candidate);
  editor_.timeline_.timeline_selection = *editor_.session_.transaction->key_selection;
  editor_.timeline_.timeline_selection.keys = std::move(resulting);
  editor_.timeline_.timeline_selection.primary_key = editor_.timeline_.timeline_selection.keys.empty() ? std::nullopt
      : std::optional{editor_.timeline_.timeline_selection.keys.back()};
  editor_.evaluate(); return {true, {}};
}

ActionResult TimelineCommands::stream_selected_key_value(double value) {
  if (!editor_.session_.transaction || !editor_.session_.transaction->key_selection)
    return {false, "Key edits require a key transaction"};
  auto edits = selected_edits(editor_.session_.transaction->before.document, *editor_.session_.transaction->key_selection);
  for (auto& edit : edits) {
    if (!std::holds_alternative<double>(edit.value))
      return {false, "Value editing requires numeric keys"};
    edit.value = value;
  }
  Document candidate = editor_.session_.document;
  if (!candidate.edit_animation_keys(edits, false, nullptr, &editor_.session_.transaction->before.document)) return {false, "Key value must be finite"};
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  return {true, {}};
}

ActionResult TimelineCommands::stream_selected_key_tangents(AnimationTangentMode mode,
    std::optional<double> incoming, std::optional<double> outgoing,
    std::optional<double> incoming_weight, std::optional<double> outgoing_weight,
    std::optional<Point> incoming_control, std::optional<Point> outgoing_control, bool symmetrize) {
  if (!editor_.session_.transaction || !editor_.session_.transaction->key_selection)
    return {false, "Tangent edits require a key transaction"};
  const auto& baseline = editor_.session_.transaction->before.document;
  auto edits = selected_edits(baseline, *editor_.session_.transaction->key_selection);
  for (auto& edit : edits) {
    const auto* track = baseline.find_container_animation_track(edit.key.track);
    if (!track || track->value_type != AnimationValueType::number)
      return {false, "Tangents require numeric keys"};
    const auto key = std::ranges::find(track->keys, edit.key.key, &AnimationKey::id);
    const auto index = static_cast<std::size_t>(key - track->keys.begin());
    if (symmetrize) {
      const double left = index ? key->frame - track->keys[index - 1].frame : 0;
      const double right = index + 1 < track->keys.size() ? track->keys[index + 1].frame - key->frame : 0;
      const auto in = animation_key_control(*track, index, true), out = animation_key_control(*track, index, false);
      Point vector = left > 0 && right > 0 ? Point{(out.x - in.x) * .5, (out.y - in.y) * .5}
          : left > 0 ? Point{-in.x, -in.y} : out;
      const double reach = left > 0 && right > 0 ? std::min(left, right) : std::max(left, right);
      if (vector.x > reach && vector.x > 0) { vector.y *= reach / vector.x; vector.x = reach; }
      const double slope = vector.x > 1e-15 ? std::clamp(vector.y / vector.x, -1e9, 1e9)
          : vector.y == 0 ? 0 : std::copysign(1e9, vector.y);
      edit.tangents = {AnimationTangentMode::unified, slope, slope,
          left > 0 ? vector.x / left : 0, right > 0 ? vector.x / right : 0};
      if (left > 0) edit.tangents.incoming_control = Point{vector.x / left, -vector.y};
      if (right > 0) edit.tangents.outgoing_control = Point{vector.x / right, vector.y};
      edit.interpolation = AnimationInterpolation::spline;
      continue;
    }
    edit.tangents = {mode, incoming.value_or(animation_key_slope(*track, index, true)),
                          outgoing.value_or(animation_key_slope(*track, index, false)),
                          incoming_weight.value_or(key->tangents.incoming_weight),
                          outgoing_weight.value_or(key->tangents.outgoing_weight)};
    edit.tangents.incoming_control = incoming_control ? incoming_control :
        !incoming_weight ? key->tangents.incoming_control : std::nullopt;
    edit.tangents.outgoing_control = outgoing_control ? outgoing_control :
        !outgoing_weight ? key->tangents.outgoing_control : std::nullopt;
    edit.interpolation = AnimationInterpolation::spline;
    if (mode == AnimationTangentMode::automatic) edit.tangents = {};
    if (mode == AnimationTangentMode::unified) {
      const double slope = outgoing.value_or(incoming.value_or(edit.tangents.outgoing));
      edit.tangents.incoming = edit.tangents.outgoing = slope;
    }
    if (mode != AnimationTangentMode::automatic) {
      for (const bool in : {true, false}) {
        auto& raw = in ? edit.tangents.incoming_control : edit.tangents.outgoing_control;
        if (!raw || (in ? incoming_control.has_value() : outgoing_control.has_value())) continue;
        const bool changed = mode == AnimationTangentMode::unified
            ? incoming.has_value() || outgoing.has_value() || (in && key->tangents.mode == AnimationTangentMode::broken)
            : (in ? incoming.has_value() : outgoing.has_value());
        if (!changed) continue;
        const double slope = in ? edit.tangents.incoming : edit.tangents.outgoing;
        const double span = in ? (index > 0 ? static_cast<double>(key->frame) - track->keys[index - 1].frame : 0)
            : (index + 1 < track->keys.size() ? static_cast<double>(track->keys[index + 1].frame) - key->frame : 0);
        if (span > 0 && raw->x == 0 && raw->y != 0) {
          // A subdivided vertical tangent must not collapse when it is rotated.
          const double length = std::abs(raw->y);
          raw->x = length / std::hypot(1.0, slope) / span;
          (in ? edit.tangents.incoming_weight : edit.tangents.outgoing_weight) = std::clamp(raw->x, 0.0, 1.0);
        }
        raw->y = (in ? -1.0 : 1.0) * span * raw->x * slope;
      }
    }
  }
  Document candidate = editor_.session_.document;
  if (!candidate.edit_animation_keys(edits, false, nullptr, &editor_.session_.transaction->before.document)) return {false, "Invalid tangent edit"};
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  return {true, {}};
}

}  // namespace vecto::core
