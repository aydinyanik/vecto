#pragma once
// Storyboard voice-over (docs/features/storyboard-voice.md): turns a generated WAV file into an
// editorial audio clip, off the editor thread. Built with the linked media jobs, which decode audio.
#include <filesystem>
#include <memory>
#include <stop_token>

namespace vecto::core {
struct ImageIntent;
}

namespace vecto::ui::windows {

// The prepared clip (streamed audio, its duration and digest). Throws with a message a user can read,
// also when this build cannot decode audio.
[[nodiscard]] std::shared_ptr<const core::ImageIntent> open_voice_clip(const std::filesystem::path& wav, std::stop_token = {});

}  // namespace vecto::ui::windows
