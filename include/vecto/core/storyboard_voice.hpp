#pragma once
// Storyboard voice-over (docs/features/storyboard-voice.md): a shot's Dialogue spoken by a
// downloadable Kokoro voice and fitted to the shot's length. The generated sound is an ordinary
// editorial audio clip the shot links to; these helpers say where it goes and when it is stale.
#include "vecto/core/artboard_composition.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace vecto::core {

// Silence before the first word and after the last, inside the shot.
inline constexpr double kShotVoiceLeadSeconds = 0.15;
inline constexpr double kShotVoiceTailSeconds = 0.25;

// The voice-over starts this long after the shot's Parent In.
[[nodiscard]] inline double shot_voice_start(const ArtboardCompositionIntent& shot) noexcept {
  return shot.in_seconds + kShotVoiceLeadSeconds;
}

// How long the speech may last: the shot less the lead and tail, at least a tenth of a second.
[[nodiscard]] inline double shot_voice_target_seconds(const ArtboardCompositionIntent& shot) noexcept {
  const double length = shot.out_seconds - shot.in_seconds;
  return std::max(0.1, length - kShotVoiceLeadSeconds - kShotVoiceTailSeconds);
}

// A fingerprint of what the voice-over is made from: dialogue, voice and the shot's length
// (to the millisecond). A shot whose voice_source differs needs Generate Voice again.
[[nodiscard]] inline std::string shot_voice_source(const ArtboardCompositionIntent& shot) {
  std::uint64_t hash = 14695981039346656037ull;
  const auto mix = [&](std::string_view text) {
    for (const unsigned char c : text) {
      hash ^= c;
      hash *= 1099511628211ull;
    }
    hash ^= 0xff;
    hash *= 1099511628211ull;
  };
  mix(shot.dialogue);
  mix(shot.voice);
  mix(std::to_string(std::llround((shot.out_seconds - shot.in_seconds) * 1000)));
  char text[17]{};
  std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(hash));
  return text;
}

// Whether the shot asks for a voice-over: a voice and some dialogue that is not only spaces.
[[nodiscard]] inline bool shot_has_voice(const ArtboardCompositionIntent& shot) noexcept {
  return !shot.voice.empty() &&
      std::ranges::any_of(shot.dialogue, [](unsigned char c) { return c > ' '; });
}

// A shot's voice-over state for its card and the API.
enum class ShotVoiceState : std::uint8_t { none, missing, current, stale };
inline constexpr std::array<std::string_view, 4> kShotVoiceStateTokens{"none", "missing", "current", "stale"};

[[nodiscard]] inline ShotVoiceState shot_voice_state(const ArtboardCompositionIntent& shot, bool clip_exists) {
  if (!shot_has_voice(shot)) return ShotVoiceState::none;
  if (shot.voice_clip.text().empty() || !clip_exists) return ShotVoiceState::missing;
  return shot.voice_source == shot_voice_source(shot) ? ShotVoiceState::current : ShotVoiceState::stale;
}

}  // namespace vecto::core
