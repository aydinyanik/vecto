#pragma once
#include "vecto/core/sound_effector.hpp"
#include <optional>
#include <span>
#include <stop_token>

namespace vecto::core {
struct SoundAudioData;
// A disposable constant-tempo estimate, not a claim about musical bar boundaries.
struct SoundBeatAnalysis final {
  double bpm{}, first_beat_seconds{}, confidence{};
  std::vector<double> beats;
};
[[nodiscard]] SoundBeatAnalysis analyze_sound_beats(const SoundAudioData&, std::stop_token = {});
struct SoundBeatTick final {
  double seconds{};
  std::int64_t index{};
  bool bar{};
};
[[nodiscard]] std::vector<SoundBeatTick> sound_beat_grid(
    const SoundRhythmIntent&, double first_seconds, double last_seconds, std::size_t maximum = 512,
    std::span<const SoundBeatMarker> markers = {});
[[nodiscard]] std::optional<double> sound_tap_tempo(std::span<const double> tap_seconds);
// Command inputs. Tempo corrections preserve the scene anchor unless supplied.
struct SoundBeatGridEdit final {
  std::optional<double> bpm;
  double tempo_scale{1.0};
  std::optional<double> first_beat_seconds;
  bool source_time{};
};
} // namespace vecto::core
