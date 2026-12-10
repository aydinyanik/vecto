#pragma once
#include "vecto/core/animation.hpp"
#include <cmath>

namespace vecto::core {
inline constexpr std::string_view kArtboardAudioLimiter = "artboard.audio.limiter";
inline constexpr std::string_view kArtboardAudioCeiling = "artboard.audio.ceiling";
inline constexpr double kArtboardAudioCeilingMin = -24., kArtboardAudioCeilingMax = 0.;
struct ArtboardAudioOutput final {
  bool limiter{true};
  double ceiling_db{-1.};
  friend bool operator==(const ArtboardAudioOutput&, const ArtboardAudioOutput&) = default;
};
[[nodiscard]] inline bool valid_artboard_audio(const ArtboardAudioOutput& value) noexcept {
  return std::isfinite(value.ceiling_db) && value.ceiling_db >= kArtboardAudioCeilingMin &&
      value.ceiling_db <= kArtboardAudioCeilingMax;
}
// Defaults for shared authored-field reset. Edits/reset use ArtboardCommands::edit_audio_output.
[[nodiscard]] std::optional<AnimationValue> artboard_audio_default(std::string_view property) noexcept;
} // namespace vecto::core
