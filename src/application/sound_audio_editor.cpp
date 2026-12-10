#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/field_commands.hpp"
#include <algorithm>
#include <cmath>
#include <exception>

namespace vecto::core {
ActionResult FieldCommands::set_sound_audio_source(const std::vector<Uuid>& owners, const PreparedSoundAudio& prepared) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit || owners.empty() || !prepared.data ||
      prepared.cancelled || !prepared.error.empty()) return {false, "Finish the active edit and prepare a valid WAV first"};
  auto candidate = editor_.session_.document;
  for (const auto& id : owners) {
    const SoundObjectIntent* source = candidate.find_sound(id);
    if (!source && editor_.session.evaluated_document().find_sound(id)) source = candidate.find_field(id);
    if (!source || candidate.effective_lock(id, LockScope::full_branch))
      return {false, "Sound source selection is no longer editable"};
    auto next = *source; next.sound_audio.source = prepared.source;
    if (!candidate.replace_sound(id, next)) return {false, "Invalid WAV reference"};
  }
  try { editor_.evaluation_.evaluator().publish_sound_audio(candidate, sound_audio_key(prepared.source), prepared.data); }
  catch (const std::exception& error) { return {false, error.what()}; }
  const auto before = editor_.snapshot(); const bool changed = candidate != editor_.session_.document;
  editor_.session_.document = std::move(candidate); editor_.evaluate();
  if (changed) editor_.push_history("Link Sound WAV", before);
  return {true, {}};
}
void FieldCommands::publish_sound_audio(std::string key, std::shared_ptr<const SoundAudioData> data) {
  editor_.evaluation_.evaluator().publish_sound_audio(editor_.session_.document, std::move(key), std::move(data)); editor_.evaluate();
}
ActionResult FieldCommands::edit_sound_beat_grid(const SoundBeatGridEdit& edit) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the active edit before correcting the beat grid"};
  if (!std::isfinite(edit.tempo_scale) || edit.tempo_scale <= 0 ||
      (edit.bpm && (!std::isfinite(*edit.bpm) || *edit.bpm < 1 || *edit.bpm > 999)) ||
      (edit.first_beat_seconds && !std::isfinite(*edit.first_beat_seconds))) return {false, "Invalid beat grid correction"};
  struct Group { double bpm, offset; bool keyed; std::vector<Uuid> owners; };
  std::vector<Group> groups;
  // Capture every displayed value before applying any edit to preserve mixed companions.
  for (const auto& id : editor_.session_.selection.ordered) {
    const auto* sound = editor_.session.evaluated_document().find_sound(id);
    if (!sound) continue;
    if (editor_.session_.document.effective_lock(id, LockScope::full_branch)) return {false, "Sound selection is locked"};
    auto rhythm = sound->sound;
    const double anchor = edit.first_beat_seconds ? *edit.first_beat_seconds +
        (edit.source_time ? sound->sound_audio.offset_seconds - sound->sound_audio.trim_start : 0.0) : rhythm.offset_beats * 60.0 / rhythm.bpm;
    rhythm.bpm = edit.bpm.value_or(rhythm.bpm * edit.tempo_scale);
    if (rhythm.timing == SoundRhythmTiming::beat_map) {
      if (edit.bpm || edit.tempo_scale != 1.0) return {false, "Use BPM timing for tempo suggestions; edit markers for a variable beat map"};
      rhythm.offset_beats = edit.first_beat_seconds ? sound_map_beat_at(sound->sound_beats, anchor) : rhythm.offset_beats;
    } else rhythm.offset_beats = anchor * rhythm.bpm / 60.0;
    if (!valid_sound_rhythm(rhythm)) return {false, "Beat grid correction exceeds the tempo or offset range"};
    const auto* tempo_track = editor_.session_.document.find_container_animation_track(id, "effector.sound.bpm");
    const auto* offset_track = editor_.session_.document.find_container_animation_track(id, "effector.sound.offset");
    const bool keyed = editor_.timeline_.auto_key || (tempo_track && tempo_track->enabled) || (offset_track && offset_track->enabled);
    const auto group = std::ranges::find_if(groups, [&](const auto& entry) { return entry.bpm == rhythm.bpm && entry.offset == rhythm.offset_beats && entry.keyed == keyed; });
    if (group == groups.end()) groups.push_back({rhythm.bpm, rhythm.offset_beats, keyed, {id}});
    else group->owners.push_back(id);
  }
  if (groups.empty()) return {false, "Select a Sound Field or Effector to correct its beat grid"};
  const auto before = editor_.snapshot();
  for (const auto& group : groups) {
    std::vector<PropertyEdit> edits;
    if (edit.bpm || edit.tempo_scale != 1.0) edits.push_back({"effector.sound.bpm", group.bpm});
    edits.push_back({"effector.sound.offset", group.offset});
    // Tempo and anchor are one correction. An active track keeps the paired edit
    // sampled too; the shared pipeline still honors explicitly disabled tracks.
    ActionResult result;
    {
      struct RestoreKeyMode { bool& flag; bool previous; ~RestoreKeyMode() { flag = previous; } } restore_mode{editor_.timeline_.auto_key, editor_.timeline_.auto_key};
      editor_.timeline_.auto_key = group.keyed;
      result = editor_.apply_edits(edits, group.owners);
    }
    if (!result.ok) { editor_.restore(before); return result; }
  }
  if (editor_.session_.document != before.document) editor_.push_history("Correct Sound Beat Grid", before);
  return {true, {}};
}
} // namespace vecto::core
