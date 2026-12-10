#include "vecto/core/video_time_map.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_commands.hpp"
#include <algorithm>

namespace vecto::core {
ActionResult ImageCommands::edit_recording_cleanup(RecordingCleanupEdit edit) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return {false,"Finish the active edit before changing cleanup"};
  auto candidate=editor_.session_.document;
  bool eligible=false;
  for (const auto& id:editor_.session_.selection.ordered) {
    const auto* original=editor_.session_.document.find_group(id);
    if (!original || !original->recording || original->recording->kind!=RecordingOverlayKind::cursor ||
        editor_.session_.document.effective_lock(id,LockScope::full_branch)) continue;
    eligible=true;
    auto group=*original;
    auto& cleanup=group.recording->cleanup;
    const auto* video=editor_.session_.document.raster.find_image(group.recording->video);
    std::string_view removed;
    switch (edit) {
      case RecordingCleanupEdit::add_jitter: case RecordingCleanupEdit::add_smooth: {
        const auto kind=edit==RecordingCleanupEdit::add_jitter ? RecordingCleanupKind::jitter : RecordingCleanupKind::smooth;
        if (!recording_has_operation(cleanup,kind)) cleanup.order.push_back(kind);
        break;
      }
      case RecordingCleanupEdit::remove_jitter: case RecordingCleanupEdit::remove_smooth: {
        const auto kind=edit==RecordingCleanupEdit::remove_jitter ? RecordingCleanupKind::jitter : RecordingCleanupKind::smooth;
        std::erase(cleanup.order,kind);
        for (const auto& spec:recording_cleanup_numbers) if (spec.operation==kind) cleanup.*spec.member=spec.initial;
        if (kind==RecordingCleanupKind::jitter) cleanup.jitter_enabled=true; else cleanup.smooth_enabled=true;
        removed=kind==RecordingCleanupKind::jitter ? "recording.jitter." : "recording.smooth.";
        break;
      }
      case RecordingCleanupEdit::reverse: std::ranges::reverse(cleanup.order); break;
      case RecordingCleanupEdit::whole_clip: cleanup.range.reset(); break;
      case RecordingCleanupEdit::timeline_range: {
        if (!editor_.timeline_.motion_path_range || !video || !video->video) return {false,"Select a timeline range for the recording"};
        const auto& clip=*video->video;
        const double fps=editor_.session_.document.timeline(editor_.session_.active_artboard_id).fps;
        const double first=std::max(clip.source_in,editor_.timeline_.motion_path_range->first/fps-clip.start_seconds+clip.source_in);
        const double last=std::min(video_source_out(clip),editor_.timeline_.motion_path_range->last/fps-clip.start_seconds+clip.source_in);
        if (last<=first) return {false,"The timeline range does not overlap the recording"};
        cleanup.range=RecordingCleanupRange{first,last}; break;
      }
      case RecordingCleanupEdit::pin_playhead: {
        if (!video || !video->video || !video->recording_source) return {false,"Relink the recording input before pinning"};
        const auto time=video_source_time(editor_.session_.document,*video,editor_.timeline_.current_frame/editor_.session_.document.timeline(editor_.session_.active_artboard_id).fps);
        if (!time) return {false,"Move the playhead inside the recording"};
        const auto sample=video->recording_source->sample(*time,0);
        if (!sample.error.empty()) return {false,sample.error};
        if (!sample.pointer) return {false,"No captured cursor sample at the playhead"};
        const auto pin=sample.pointer->id;
        const auto at=std::lower_bound(cleanup.pins.begin(),cleanup.pins.end(),pin);
        if (at!=cleanup.pins.end() && *at==pin) cleanup.pins.erase(at);
        else cleanup.pins.insert(at,pin);
        break;
      }
      case RecordingCleanupEdit::clear_pins: cleanup.pins.clear(); break;
      case RecordingCleanupEdit::reset: cleanup={}; removed="recording."; break;
    }
    if (!removed.empty()) {
      std::vector<Uuid> tracks;
      for (const auto& track:candidate.container_animation_tracks())
        if (track.owner==id && track.property.starts_with(removed) && !track.property.starts_with("recording.hotspot")) tracks.push_back(track.id);
      for (const auto& track:tracks) if (!candidate.delete_animation_track(track)) return {false,"Cannot remove cleanup animation"};
    }
    if (!valid_recording_overlay(*group.recording) || !candidate.replace_group(id,std::move(group)))
      return {false,"Recording cleanup edit is out of range"};
  }
  if (!eligible) return {false,"Select an unlocked Recorded Cursor"};
  if (candidate==editor_.session_.document) return {true,{}};
  const auto before=editor_.snapshot(); editor_.session_.document=std::move(candidate);
  editor_.evaluate(); editor_.push_history("Edit Recorded Cursor Cleanup",before);
  return {true,{}};
}
} // namespace vecto::core
