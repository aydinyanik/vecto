#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/field_commands.hpp"
#include <algorithm>

namespace vecto::core {
ActionResult FieldCommands::edit_sound_beat_map(const SoundBeatMapEdit& edit) {
  if (!editor_.session_.document_open || editor_.session_.text_edit) return {false, "Select editable Sound objects"};
  if (!std::isfinite(edit.time) || edit.times.size() > kSoundBeatLimit || edit.operation > SoundBeatMapOperation::from_bpm)
    return {false, "Invalid beat-map edit"};
  Document candidate = editor_.session_.document;
  const auto& displayed = editor_.session.evaluated_document();
  std::vector<Uuid> owners;
  std::optional<std::size_t> count;
  for (const auto& owner : editor_.session_.selection.ordered) {
    const SoundObjectIntent* base = editor_.session_.document.find_sound(owner);
    if (!base) base = editor_.session_.document.find_field(owner);
    const auto* shown = displayed.find_sound(owner);
    if (!base || !shown) continue;
    if ((edit.reset_phase || edit.operation == SoundBeatMapOperation::from_bpm) &&
        shown->sound.timing != SoundRhythmTiming::beat_map)
      return {false, "Choose Beat Map timing for all selected Sounds before initializing their maps"};
    if (editor_.session_.document.effective_lock(owner, LockScope::full_branch) || editor_.session_.document.effective_lock(owner, LockScope::hierarchy))
      return {false, "Sound beat map is locked"};
    if (edit.operation != SoundBeatMapOperation::replace && edit.operation != SoundBeatMapOperation::from_bpm) {
      if (count && *count != shown->sound_beats.size()) return {false, "Beat maps need matching marker counts for this multi-edit"};
      count = shown->sound_beats.size();
    }
    auto next = *base;
    auto points = shown->sound_beats;
    const double offset = edit.source_time ? shown->sound_audio.offset_seconds - shown->sound_audio.trim_start : 0.0;
    const double time = edit.time + offset;
    if (edit.operation == SoundBeatMapOperation::from_bpm) {
      points.clear();
      const double period = 60.0 / shown->sound.bpm, anchor = shown->sound.offset_beats * period;
      const auto audio = editor_.evaluation_.evaluator().sound_audio(shown->sound_audio.source);
      const double end = std::max(anchor + 8 * period, audio ? shown->sound_audio.offset_seconds +
          std::max(0.0, std::min(shown->sound_audio.trim_end, audio->duration) - shown->sound_audio.trim_start) : anchor);
      const auto size = static_cast<std::size_t>(std::clamp(std::ceil((end - anchor) / period) + 1, 2.0, double(kSoundBeatLimit)));
      for (std::size_t i = 0; i < size; ++i)
        points.push_back({i < base->sound_beats.size() ? base->sound_beats[i].id : make_uuid_v7(), anchor + i * period});
    } else if (edit.operation == SoundBeatMapOperation::replace) {
      points.clear();
      for (std::size_t i = 0; i < edit.times.size(); ++i)
        points.push_back({i < base->sound_beats.size() ? base->sound_beats[i].id : make_uuid_v7(), edit.times[i] + offset});
    } else if (edit.operation == SoundBeatMapOperation::insert) {
      if (edit.index > points.size() || points.size() >= kSoundBeatLimit) return {false, "Invalid marker insertion"};
      double inserted = time;
      if (edit.interpolate && points.size() >= 2) {
        inserted = edit.index == 0 ? 2 * points[0].time - points[1].time :
            edit.index == points.size() ? 2 * points.back().time - points[points.size() - 2].time :
            (points[edit.index - 1].time + points[edit.index].time) * .5;
      }
      points.insert(points.begin() + edit.index, {make_uuid_v7(), inserted});
    } else {
      if (edit.index >= points.size()) return {false, "Select an existing beat marker"};
      if (edit.operation == SoundBeatMapOperation::move) {
        if (!edit.interpolate) points[edit.index].time = time;
        else if (edit.index && edit.index + 1 < points.size())
          points[edit.index].time = (points[edit.index - 1].time + points[edit.index + 1].time) * .5;
        else if (points.size() > 2) points[edit.index].time = edit.index == 0 ?
            2 * points[1].time - points[2].time : 2 * points[edit.index - 1].time - points[edit.index - 2].time;
      }
      else {
        if (points.size() <= 2) return {false, "Keep at least two beat markers"};
        points.erase(points.begin() + edit.index);
      }
    }
    if (!valid_sound_beats(points) || points.empty()) return {false, "Keep beat markers ordered, at least 1 ms apart, within the scene-time range"};
    for (const auto& old : base->sound_beats)
      if (std::ranges::find(points, old.id, &SoundBeatMarker::id) == points.end() &&
          editor_.session_.document.find_container_animation_track(owner, sound_beat_property(old.id)))
        return {false, "Remove the marker's animation track before removing the marker"};
    next.sound_beats = points;
    if (!candidate.replace_sound(owner, next)) return {false, "Invalid Sound beat map"};
    std::vector<AnimationSample> keys;
    if (edit.reset_phase || edit.operation == SoundBeatMapOperation::from_bpm) {
      const auto* track = candidate.find_container_animation_track(owner, "effector.sound.offset");
      if (track ? track->enabled : editor_.timeline_.auto_key) keys.push_back({{}, owner, "effector.sound.offset", 0.0});
      else next.sound.offset_beats = 0.0;
    }
    for (auto& point : next.sound_beats) {
      const auto old = std::ranges::find(base->sound_beats, point.id, &SoundBeatMarker::id);
      const auto visible = std::ranges::find(shown->sound_beats, point.id, &SoundBeatMarker::id);
      const bool changed = visible == shown->sound_beats.end() || point.time != visible->time;
      if (!changed && old != base->sound_beats.end()) { point.time = old->time; continue; }
      const auto property = sound_beat_property(point.id);
      if (!animation_component_editable(candidate, {owner, property})) return {false, "Beat marker is not editable"};
      const auto* track = candidate.find_container_animation_track(owner, property);
      if (track ? track->enabled : editor_.timeline_.auto_key) {
        keys.push_back({{}, owner, property, point.time});
        if (old != base->sound_beats.end()) point.time = old->time;
      }
    }
    // Base and sampled maps both remain ordered; no sampled companion is baked.
    if (!candidate.replace_sound(owner, next)) return {false, "This edit would cross an authored companion marker"};
    for (const auto& key : keys)
      if (!candidate.upsert_animation_key(owner, key.property, editor_.timeline_.current_frame, key.value, editor_.timeline_.default_interpolation))
        return {false, "Unable to key beat marker"};
    owners.push_back(owner);
  }
  if (owners.empty() || !candidate.finite()) return {false, "Select compatible Sound Fields or Effectors"};
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  publish_component_edit(editor_.session_.document, std::move(candidate), owners); editor_.evaluate();
  if (before) editor_.push_history("Edit Sound Beat Map", *before);
  return {true, {}};
}
} // namespace vecto::core
