#include "vecto/core/editor_core.hpp"
#include "vecto/core/motion_commands.hpp"

#include <algorithm>

namespace vecto::core {
ActionResult MotionCommands::set_selected_key_procedure(std::optional<AnimationProcedure> procedure, MotionKeySide side) {
  if (editor_.session_.transaction) return {false, "Finish the active gesture first"};
  auto targets = motion_key_targets(editor_.session_.document, editor_.timeline_.timeline_selection.keys, side, !procedure);
  if (!procedure && side == MotionKeySide::selected_intervals) {
    for (const auto& ref : editor_.timeline_.timeline_selection.keys) {
      const auto* track = editor_.session_.document.find_container_animation_track(ref.track);
      if (!track) continue;
      const auto key = std::ranges::find(track->keys, ref.key, &AnimationKey::id);
      const MotionKeyTarget target{ref, false};
      if (key != track->keys.end() && key->procedure && std::ranges::find(targets, target) == targets.end())
        targets.push_back(target);
    }
  }
  if (targets.empty()) return {false, "Select numeric keys with a neighboring key on the chosen side"};
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::vector<Uuid> owners;
  for (const bool departure : {false, true}) {
    std::vector<TrackKeyRef> refs;
    for (const auto& target : targets) {
      if (target.departure != departure) continue;
      refs.push_back(target.ref);
      if (const auto* track = editor_.session_.document.find_container_animation_track(target.ref.track))
        if (std::ranges::find(owners, track->owner) == owners.end()) owners.push_back(track->owner);
    }
    if (!refs.empty() && !candidate.set_animation_procedures(refs, procedure, departure))
      return {false, "Motion preset requires unlocked, enabled numeric tracks and valid parameters"};
  }
  // Both endpoint roles publish atomically as a single owner invalidation/history step.
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluate();
  if (editor_.session_.document != before.document) editor_.push_history(procedure ? "Apply Motion Preset" : "Remove Motion Preset", before);
  return {true, {}};
}
ActionResult MotionCommands::set_selected_curve_preset(std::optional<AnimationProcedure> procedure) {
  if (editor_.session_.transaction) return {false, "Finish the active gesture first"};
  const auto refs = procedural_transition_targets(editor_.session_.document, editor_.timeline_.timeline_selection.keys);
  if (refs.empty()) return {false, "Select numeric keys with a following interval"};
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  // Endpoint profiles override interpolation, so replacing a preset must clear
  // the departure profile too, including when returning to a straight segment.
  if (!candidate.set_animation_procedures(refs, {}, true) ||
      !candidate.set_animation_procedures(refs, procedure) ||
      !candidate.set_animation_key_interpolation(refs,
          procedure ? AnimationInterpolation::spline : AnimationInterpolation::linear))
    return {false, "Curve presets require unlocked, enabled numeric tracks and valid parameters"};
  std::vector<Uuid> owners;
  for (const auto& ref : refs) {
    const auto* track = candidate.find_container_animation_track(ref.track);
    if (std::ranges::find(owners, track->owner) == owners.end()) owners.push_back(track->owner);
  }
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluate();
  if (editor_.session_.document != before.document) editor_.push_history("Apply Curve Preset", before);
  return {true, {}};
}
ActionResult MotionCommands::clear_selected_dormant_motion() {
  if (editor_.session_.transaction) return {false, "Finish the active gesture first"};
  std::vector<TrackKeyRef> refs;
  std::vector<Uuid> owners;
  for (const auto& ref : editor_.timeline_.timeline_selection.keys) {
    const auto* track = editor_.session_.document.find_container_animation_track(ref.track);
    if (!track || track->value_type != AnimationValueType::number || track->keys.empty()) continue;
    const auto& key = track->keys.back();
    if (key.id != ref.key || (!key.procedure && !key.departure_procedure)) continue;
    refs.push_back(ref);
    if (std::ranges::find(owners, track->owner) == owners.end()) owners.push_back(track->owner);
  }
  if (refs.empty()) return {false, "Select final keys with dormant motion"};
  Document candidate = editor_.session_.document;
  if (!candidate.set_animation_procedures(refs, {}, false) ||
      !candidate.set_animation_procedures(refs, {}, true))
    return {false, "Clearing dormant motion requires unlocked, enabled numeric tracks"};
  end_motion_audition();
  const auto before = editor_.snapshot();
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluate(); editor_.push_history("Clear Dormant Motion", before);
  return {true, {}};
}

ActionResult MotionCommands::stream_key_procedure(TrackKeyRef ref, AnimationProcedure procedure, bool departure) {
  return stream_motion_profiles({{ref, departure, procedure, {}}});
}
ActionResult MotionCommands::stream_motion_connection(TrackKeyRef ref, AnimationMotionConnection connection) {
  return stream_motion_profiles({{ref, false, {}, connection}});
}
ActionResult MotionCommands::stream_motion_profiles(const std::vector<MotionProfileEdit>& edits) {
  if (!editor_.session_.transaction || !editor_.session_.transaction->key_selection)
    return {false, "Motion controls require a key transaction"};
  // Selecting either endpoint permits editing the visible neighboring profiles;
  // the handle itself carries the exact endpoint role, never inferred from selection.
  const auto refs = motion_key_side_targets(editor_.session_.transaction->before.document,
      editor_.session_.transaction->key_selection->keys, MotionKeySide::both);
  Document candidate = editor_.session_.document;
  for (const auto& edit : edits) {
    if (std::ranges::find(refs, edit.ref) == refs.end())
      return {false, "Select the procedural transition first"};
    if ((!edit.procedure && !edit.connection) ||
        (edit.procedure && !candidate.set_animation_procedures({edit.ref}, edit.procedure, edit.departure)) ||
        (edit.connection && !candidate.set_animation_motion_connection(edit.ref, *edit.connection)))
      return {false, "Invalid procedural motion settings"};
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  return {true, {}};
}
}  // namespace vecto::core
