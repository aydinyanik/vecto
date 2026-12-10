#include "vecto/core/editor_core.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/motion_commands.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core {
bool EditorCore::motion_audition_context_valid() const noexcept {
  return timeline_.motion_audition && timeline_.motion_audition->session == session_.document_session_generation &&
      timeline_.motion_audition->source_revision == session_.document.mutation_revision() &&
      timeline_.motion_audition->artboard == session_.active_artboard_id && timeline_.motion_audition->keys == timeline_.timeline_selection.keys &&
      timeline_.motion_audition->tracks == timeline_.timeline_selection.tracks && timeline_.motion_audition->primary == timeline_.timeline_selection.primary_key &&
      timeline_.motion_audition->owners == session_.selection.ordered;
}
bool MotionCommands::motion_audition_active() const noexcept { return editor_.motion_audition_context_valid(); }
std::weak_ptr<MotionAuditionState> MotionCommands::motion_audition_lifetime() const noexcept { return editor_.timeline_.motion_audition; }
const Document& MotionCommands::animation_display_document() const noexcept {
  return editor_.motion_audition_context_valid() ? editor_.timeline_.motion_audition->candidate : editor_.session_.document;
}
ActionResult MotionCommands::begin_motion_audition(std::optional<AnimationProcedure> procedure, MotionKeySide side) {
  if (editor_.session_.transaction) return {false, "Finish the active gesture before auditioning motion"};
  if (procedure && !valid_animation_procedure(*procedure)) return {false, "Invalid motion preview"};
  const auto targets = motion_key_targets(editor_.session_.document, editor_.timeline_.timeline_selection.keys, side);
  if (targets.empty()) return {false, "Select numeric keys with a neighboring interval"};
  for (const auto& target : targets) {
    const auto* track = editor_.session_.document.find_container_animation_track(target.ref.track);
    if (!track || !animation_component_editable(editor_.session_.document, {track->owner, track->property}))
      return {false, "Motion preview requires editable numeric tracks"};
  }
  if (editor_.timeline_.motion_audition && (!editor_.motion_audition_context_valid() || editor_.timeline_.motion_audition->targets != targets)) end_motion_audition();
  MotionAuditionState state;
  if (editor_.timeline_.motion_audition) state = *editor_.timeline_.motion_audition;
  else {
    state.candidate = editor_.session_.document; state.source_revision = editor_.session_.document.mutation_revision();
    state.session = editor_.session_.document_session_generation; state.artboard = editor_.session_.active_artboard_id;
    state.keys = editor_.timeline_.timeline_selection.keys; state.tracks = editor_.timeline_.timeline_selection.tracks;
    state.primary = editor_.timeline_.timeline_selection.primary_key; state.owners = editor_.session_.selection.ordered; state.targets = targets;
    state.original_frame = editor_.timeline_.current_frame; state.was_playing = editor_.timeline_.playing; state.fps = editor_.timeline.active_timeline().fps;
  }
  if (!procedure) state.candidate = editor_.session_.document;
  else for (const bool departure : {false, true}) {
    std::vector<TrackKeyRef> refs;
    for (const auto& target : targets) if (target.departure == departure) refs.push_back(target.ref);
    if (!refs.empty() && !state.candidate.set_animation_procedures(refs, procedure, departure))
      return {false, "Cannot preview this motion on the selected tracks"};
  }
  double start = 1e9, end = -1e9;
  for (const auto& target : targets) {
    const auto* track = state.candidate.find_container_animation_track(target.ref.track);
    const auto key = std::ranges::find(track->keys, target.ref.key, &AnimationKey::id);
    if (key == track->keys.end() || std::next(key) == track->keys.end()) return {false, "Missing preview interval"};
    start = std::min(start, static_cast<double>(key->frame));
    end = std::max(end, animation_tail_end(*track, static_cast<std::size_t>(key - track->keys.begin())));
  }
  state.start = static_cast<std::int32_t>(std::clamp(std::floor(start), -1e9, 1e9));
  state.end = static_cast<std::int32_t>(std::clamp(std::ceil(end), start, 1e9));
  editor_.timeline_.motion_audition = std::make_shared<MotionAuditionState>(std::move(state));
  editor_.timeline_.current_frame = editor_.timeline_.motion_audition->start; editor_.timeline_.playing = false;
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  editor_.evaluate();
  return {true, {}};
}
bool MotionCommands::tick_motion_audition(double seconds) {
  if (!editor_.timeline_.motion_audition) return false;
  if (!editor_.motion_audition_context_valid()) { end_motion_audition(); return true; }
  if (!std::isfinite(seconds) || seconds < 0) return false;
  const auto& state = *editor_.timeline_.motion_audition;
  const auto length = static_cast<std::int64_t>(state.end) - state.start + 1;
  const auto elapsed = std::floor(std::min(seconds, 1e9) * state.fps);
  const auto offset = static_cast<std::int64_t>(std::fmod(elapsed, static_cast<double>(length)));
  const auto frame = static_cast<std::int32_t>(state.start + offset);
  if (frame == editor_.timeline_.current_frame) return false;
  editor_.timeline_.current_frame = frame; editor_.evaluate(); return true;
}
void MotionCommands::end_motion_audition() {
  if (!editor_.timeline_.motion_audition) return;
  const auto original_frame = editor_.timeline_.motion_audition->original_frame;
  const bool resume = editor_.timeline_.motion_audition->was_playing;
  const bool same_context = editor_.timeline_.motion_audition->session == editor_.session_.document_session_generation && editor_.timeline_.motion_audition->artboard == editor_.session_.active_artboard_id;
  editor_.timeline_.motion_audition.reset();
  if (same_context) {
    const auto timeline = editor_.timeline.active_timeline();
    editor_.timeline_.current_frame = std::clamp(original_frame, timeline.playback_start, timeline.playback_end);
    editor_.timeline_.playing = resume;
  }
  editor_.evaluation_.set_quality(editor_.timeline_.playing ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
}

std::optional<MotionPathRange> MotionCommands::motion_path_range() const noexcept { return editor_.timeline_.motion_path_range; }

ActionResult MotionCommands::set_motion_path_range(std::optional<MotionPathRange> range) {
    if (range && (!std::isfinite(range->first) || !std::isfinite(range->last) ||
        range->first < -1e9 || range->last > 1e9 || range->first > range->last))
      return {false, "Invalid motion path display range"};
    editor_.timeline_.motion_path_range = range; return {true, {}};
  }

}  // namespace vecto::core
