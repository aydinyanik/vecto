#pragma once
#include "vecto/core/match_const.hpp"
#include <concepts>
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/storyboard_shot.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {
enum class CompositionPlayback : std::uint8_t { transparent, hold_frame, hold_ends, loop };
// An explicit, childless reference to a root artboard. Times are seconds in the
// owning/source artboard's timebase, never workspace coordinates or frame counts.
struct ArtboardCompositionIntent final {
  Uuid source;
  double in_seconds{};
  double out_seconds{10};
  double source_offset_seconds{};
  double speed{1};
  double hold_seconds{};
  CompositionPlayback playback{CompositionPlayback::transparent};
  bool ignore_background{};
  bool preserve_frame_rate{};
  // Storyboard shot (Stage 12b): what happens, what is said and how it is shot.
  // Descriptive text and choices, saved and not animated.
  std::string action;
  std::string dialogue;
  ShotDetails details{};
  // Storyboard voice-over: the voice that speaks the dialogue (a Kokoro voice id such as
  // "af_heart"; empty: none), the editorial audio clip Generate Voice made for this shot (replaced
  // by the next Generate Voice) and a fingerprint of the dialogue, voice and timing it was made from.
  std::string voice;
  Uuid voice_clip;
  std::string voice_source;
  friend bool operator==(const ArtboardCompositionIntent&, const ArtboardCompositionIntent&) = default;
};
inline constexpr std::size_t kMaximumShotVoice = 64, kMaximumShotVoiceSource = 64;
// A voice id: lowercase letters, digits and underscores (Kokoro's names), or empty.
inline bool valid_shot_voice(std::string_view voice) noexcept {
  return voice.size() <= kMaximumShotVoice && std::ranges::all_of(voice, [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
}
struct CompositionNumber final {
  std::string_view id, label;
  double ArtboardCompositionIntent::*member;
  double low, high, step;
};
struct CompositionTimingEdit final { Uuid id; ArtboardCompositionIntent timing; };
inline constexpr std::array kCompositionNumbers{
    CompositionNumber{"composition.in", "Parent In (s)", &ArtboardCompositionIntent::in_seconds, -1000000, 1000000, .01},
    CompositionNumber{"composition.out", "Parent Out (s)", &ArtboardCompositionIntent::out_seconds, -1000000, 1000000, .01},
    CompositionNumber{"composition.offset", "Source Offset (s)", &ArtboardCompositionIntent::source_offset_seconds, -1000000, 1000000, .01},
    CompositionNumber{"composition.speed", "Speed", &ArtboardCompositionIntent::speed, .001, 1000, .01},
    CompositionNumber{"composition.hold", "Hold Frame (s)", &ArtboardCompositionIntent::hold_seconds, -1000000, 1000000, .01}};
inline const CompositionNumber* composition_number(std::string_view id) noexcept {
  for (const auto& spec : kCompositionNumbers) if (spec.id == id) return &spec;
  return nullptr;
}
template <class V> requires std::same_as<std::remove_const_t<V>, ArtboardCompositionIntent>
match_const_t<V, bool>* composition_boolean(V& value, std::string_view id) noexcept {
  if (id == "composition.ignore_background") return &value.ignore_background;
  if (id == "composition.preserve_frame_rate") return &value.preserve_frame_rate;
  return nullptr;
}
inline constexpr std::array<std::string_view, 4> kCompositionPlaybackNames{
    "Transparent", "Hold Frame", "Hold Ends", "Loop"};
inline bool valid_composition(const ArtboardCompositionIntent& value) noexcept {
  if (!is_uuid_v7(value.source.text()) || value.action.size() > kMaximumShotText ||
      value.dialogue.size() > kMaximumShotText || !valid_shot_details(value.details) ||
      !valid_shot_voice(value.voice) || value.voice_source.size() > kMaximumShotVoiceSource ||
      (!value.voice_clip.text().empty() && !is_uuid_v7(value.voice_clip.text())) ||
      static_cast<unsigned>(value.playback) >= kCompositionPlaybackNames.size()) return false;
  for (const auto& spec : kCompositionNumbers) {
    const auto number = value.*spec.member;
    if (!std::isfinite(number) || number < spec.low || number > spec.high) return false;
  }
  // Independently keyed endpoints may cross. The resulting interval is empty.
  return true;
}
// Inclusive authored frame range becomes a half-open seconds interval. elapsed
// is the integral of speed since Parent In (not instantaneous speed * elapsed).
inline std::optional<double> composition_source_seconds(const ArtboardCompositionIntent& value,
    double parent_seconds, double source_first, double source_last, double source_fps,
    double elapsed) noexcept {
  if (!std::isfinite(parent_seconds) || parent_seconds < value.in_seconds || parent_seconds >= value.out_seconds ||
      !(source_fps > 0) || source_last < source_first) return {};
  const double begin = source_first / source_fps;
  const double end = (source_last + 1) / source_fps;
  double time = value.playback == CompositionPlayback::hold_frame ? value.hold_seconds : value.source_offset_seconds + elapsed;
  if (value.playback == CompositionPlayback::loop) {
    const auto duration = end - begin;
    time = begin + std::fmod(std::fmod(time - begin, duration) + duration, duration);
  } else if (value.playback == CompositionPlayback::hold_ends || value.playback == CompositionPlayback::hold_frame) {
    time = std::clamp(time, begin, source_last / source_fps);
  } else if (time < begin || time >= end) return {};
  if (value.preserve_frame_rate) time = (source_first + std::floor((time - begin) * source_fps + 1e-9)) / source_fps;
  return std::isfinite(time) ? std::optional{time} : std::nullopt;
}
} // namespace vecto::core
