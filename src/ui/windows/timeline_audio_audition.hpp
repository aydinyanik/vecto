#pragma once
#include "audio/sound_audio_output.hpp"
#include "vecto/core/editor_types.hpp"

#include <cstdint>
#include <optional>

namespace vecto::ui::windows {
// A paused frame change plays exactly that frame, so lip-sync hears what the frame shows.
class TimelineAudioAudition final {
 public:
  explicit TimelineAudioAudition(core::EditorServices& editor);
  // After following the transport.
  void apply(audio::SoundAudioOutput& output);
  // While the monitor is silent: requests made meanwhile never play late.
  void idle();

 private:
  core::EditorServices& editor_;
  std::optional<std::int32_t> frame_;
  std::uint64_t serial_{};
};
}  // namespace vecto::ui::windows
