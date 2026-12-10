#include "timeline_audio_audition.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {
TimelineAudioAudition::TimelineAudioAudition(core::EditorServices& editor)
    : editor_(editor), serial_(editor.timeline.audio_audition().serial) {}

void TimelineAudioAudition::apply(audio::SoundAudioOutput& output) {
  const auto frame = editor_.timeline.current_frame();
  const double fps = editor_.timeline.active_timeline().fps;
  if (editor_.timeline.playing()) frame_.reset();
  else if (frame_ && *frame_ != frame) output.audition(frame / fps, 1 / fps);
  if (!editor_.timeline.playing()) frame_ = frame;
  if (const auto& request = editor_.timeline.audio_audition(); request.serial != serial_) {
    serial_ = request.serial;
    output.audition(request.start, request.length);
  }
}

void TimelineAudioAudition::idle() {
  frame_.reset();
  serial_ = editor_.timeline.audio_audition().serial;
}
}  // namespace vecto::ui::windows
