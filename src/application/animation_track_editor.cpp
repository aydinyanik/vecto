#include "vecto/core/editor_core.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
ActionResult TimelineCommands::edit_animation_tracks(const std::vector<Uuid>& ids,
                                                     const AnimationTrackEdit& edit, bool streaming) {
  if (ids.empty()) return {false, "Select animation tracks first"};
  if (bool(editor_.session_.transaction) != streaming) return {false, "Track edits require their own transaction"};
  for (const auto value : {edit.start, edit.duration, edit.offset})
    if (value && !std::isfinite(*value)) return {false, "Track timing must be finite"};
  if (edit.duration && *edit.duration <= 0) return {false, "Track duration must be positive"};
  const auto before = editor_.snapshot();
  const auto& baseline = streaming ? editor_.session_.transaction->before.document : before.document;
  Document candidate = editor_.session_.document;
  std::vector<AnimationKeyEdit> keys;
  for (const auto& id : ids) {
    const auto* track = baseline.find_container_animation_track(id);
    if (!track || !animation_component_editable(baseline, {track->owner, track->property}))
      return {false, "Track is missing or locked"};
    if (!edit.start && !edit.duration && !edit.offset) continue;
    if (track->keys.empty() || (edit.duration && track->keys.size() < 2))
      return {false, "Track timing needs keys; duration needs at least two"};
    const double first = track->keys.front().frame;
    const double span = track->keys.back().frame - first;
    const double scale = edit.duration ? *edit.duration / span : 1;
    const double start = edit.start.value_or(first) + edit.offset.value_or(0);
    for (const auto& key : track->keys) {
      auto tangents = key.tangents;
      if (tangents.mode != AnimationTangentMode::automatic) {
        tangents.incoming /= scale; tangents.outgoing /= scale;
      }
      keys.push_back({{id, key.id}, start + (key.frame - first) * scale, key.value, tangents});
    }
  }
  if (!keys.empty() && !candidate.edit_animation_keys(keys, false, nullptr, &baseline))
    return {false, "Track timing exceeds the frame range or puts keys too close together"};
  // Key retiming restores the baseline tracks, so apply settings afterward.
  // Publish only after every track has accepted both parts of the edit.
  for (const auto& id : ids) {
    auto settings = baseline.find_container_animation_track(id)->settings;
    if (edit.before) settings.before = *edit.before;
    if (edit.after) settings.after = *edit.after;
    if (edit.before_repetitions) settings.before_repetitions = *edit.before_repetitions;
    if (edit.after_repetitions) settings.after_repetitions = *edit.after_repetitions;
    if (!candidate.set_animation_track_settings(id, settings))
      return {false, "Playback mode is not supported by the selected tracks"};
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!streaming && editor_.session_.document != before.document) editor_.push_history("Animation Track Attributes", before);
  return {true, {}};
}
}  // namespace vecto::core
