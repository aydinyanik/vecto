#pragma once

#include "vecto/core/noise.hpp"
#include "vecto/core/sound_beat_map.hpp"
#include "vecto/core/sound_band.hpp"
#include "vecto/core/sound_pattern.hpp"
#include "vecto/core/sound_structure.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

enum class SoundRhythmUnit : std::uint8_t { beats, bars };
enum class SoundRhythmMode : std::uint8_t { spike, cycle };
enum class SoundRhythmTiming : std::uint8_t { bpm, beat_map };
enum class SoundItemTiming : std::uint8_t { together, wave, random };
enum class SoundSignal : std::uint8_t { rhythm, audio, multiply, add, minimum, maximum, threshold_gate, event_gate };

struct SoundAudioSource final {
  std::string locator;
  std::string fingerprint;
  bool relative_path{true};
  friend bool operator==(const SoundAudioSource&, const SoundAudioSource&) = default;
};

struct SoundAudioIntent final : SoundBandIntent {
  SoundAudioSource source;
  std::array<SoundBandIntent, 3> bands{[] { SoundBandIntent band; band.enabled = false; return band; }(),
                                    [] { SoundBandIntent band; band.enabled = false; return band; }(),
                                    [] { SoundBandIntent band; band.enabled = false; return band; }()};
  double offset_seconds{}, gate{0.5};
  double trim_start{}, trim_end{600.0};
  bool loop{};
  friend bool operator==(const SoundAudioIntent&, const SoundAudioIntent&) = default;
};

struct SoundAudioNumber final {
  std::string_view id;
  const char* label;
  double SoundAudioIntent::*member;
  double minimum, maximum;
};
inline constexpr std::array kSoundAudioNumbers{
    SoundAudioNumber{"effector.sound.audio.trim_start", "Source In", &SoundAudioIntent::trim_start, 0.0, 600.0},
    SoundAudioNumber{"effector.sound.audio.trim_end", "Source Out", &SoundAudioIntent::trim_end, 0.0, 600.0},
    SoundAudioNumber{"effector.sound.audio.gate", "Gate Level", &SoundAudioIntent::gate, 0.0, 1.0},
    SoundAudioNumber{"effector.sound.audio.offset", "Audio Offset", &SoundAudioIntent::offset_seconds, -1'000'000.0, 1'000'000.0}};

inline bool valid_sound_audio(const SoundAudioIntent& value) noexcept {
  if (value.source.locator.empty() != value.source.fingerprint.empty() ||
      value.source.locator.size() > 32768 || value.source.fingerprint.size() > 64) return false;
  for (const auto& property : kSoundAudioNumbers) {
    const double number = value.*property.member;
    if (!std::isfinite(number) || number < property.minimum || number > property.maximum) return false;
  }
  for (std::size_t i = 0; i < kSoundBandPrefixes.size(); ++i)
    if (!valid_sound_band(sound_audio_band(value, i))) return false;
  return true;
}

inline std::vector<SplineProfilePoint> default_sound_envelope() {
  return {{make_uuid_v7(), 0.0, 0.0, {}, {1.0 / 6.0, 0.0}},
          {make_uuid_v7(), 0.5, 1.0, {-1.0 / 6.0, 0.0}, {1.0 / 6.0, 0.0}},
          {make_uuid_v7(), 1.0, 0.0, {-1.0 / 6.0, 0.0}, {}}};
}
inline std::vector<SplineProfilePoint> default_sound_response() {
  return {{make_uuid_v7(), 0.0, 0.0, {}, {1.0 / 3.0, 1.0 / 3.0}},
          {make_uuid_v7(), 1.0, 1.0, {-1.0 / 3.0, -1.0 / 3.0}, {}}};
}

struct SoundRhythmIntent final {
  double bpm{120.0};
  std::int64_t beats_per_bar{4};
  SoundRhythmUnit unit{SoundRhythmUnit::beats};
  SoundRhythmMode mode{SoundRhythmMode::spike};
  SoundRhythmTiming timing{SoundRhythmTiming::bpm};
  SoundItemTiming item_timing{SoundItemTiming::together};
  std::int64_t item_seed{};
  double every{1.0};
  double offset_beats{};
  double duration_beats{1.0};
  double member_delay_beats{0.125};
  SoundPatternIntent pattern;
  SoundStructureIntent structure;
  friend bool operator==(const SoundRhythmIntent&, const SoundRhythmIntent&) = default;
};

struct SoundRhythmNumber final {
  std::string_view id;
  const char* label;
  double SoundRhythmIntent::*member;
  double minimum, maximum;
};
inline constexpr std::array kSoundRhythmNumbers{
    SoundRhythmNumber{"effector.sound.bpm", "Tempo", &SoundRhythmIntent::bpm, 1.0, 999.0},
    SoundRhythmNumber{"effector.sound.every", "Repeat Every", &SoundRhythmIntent::every, 1.0 / 64.0, 1024.0},
    SoundRhythmNumber{"effector.sound.offset", "Start Offset", &SoundRhythmIntent::offset_beats, -1'000'000.0, 1'000'000.0},
    SoundRhythmNumber{"effector.sound.duration", "Duration", &SoundRhythmIntent::duration_beats, 1.0 / 64.0, 32768.0},
    SoundRhythmNumber{"effector.sound.member_delay", "Stagger", &SoundRhythmIntent::member_delay_beats, -1024.0, 1024.0}};

inline bool valid_sound_rhythm(const SoundRhythmIntent& value) noexcept {
  if (value.beats_per_bar < 1 || value.beats_per_bar > 32 ||
      value.unit > SoundRhythmUnit::bars || value.mode > SoundRhythmMode::cycle ||
      value.item_timing > SoundItemTiming::random || value.item_seed < 0 || value.item_seed > 2147483647 ||
      value.timing > SoundRhythmTiming::beat_map || !valid_sound_pattern(value.pattern) || !valid_sound_structure(value.structure)) return false;
  for (const auto& property : kSoundRhythmNumbers) {
    const double number = value.*property.member;
    if (!std::isfinite(number) || number < property.minimum || number > property.maximum) return false;
  }
  return true;
}

template<class Intent, class Visitor>
bool visit_sound_rhythm(Intent& value, std::string_view property, Visitor&& visit) {
  if (visit_sound_structure(value.structure, property, visit)) return true;
  if (property.starts_with("effector.sound.pattern.")) return visit_sound_pattern(value.pattern, property, visit);
  if (property == "effector.sound.timing") return visit(value.timing);
  if (property == "effector.sound.item_timing") return visit(value.item_timing);
  if (property == "effector.sound.item_seed") return visit(value.item_seed);
  for (const auto& number : kSoundRhythmNumbers)
    if (property == number.id) return visit(value.*number.member);
  if (property == "effector.sound.beats_per_bar") return visit(value.beats_per_bar);
  if (property == "effector.sound.unit") return visit(value.unit);
  if (property == "effector.sound.mode") return visit(value.mode);
  return false;
}

template<class Effector, class Visitor>
bool visit_sound_property(Effector& value, std::string_view property, Visitor&& visit) {
  if (property.starts_with(kSoundBeatPrefix)) {
    for (auto& point : value.sound_beats)
      if (property == sound_beat_property(point.id)) return visit(point.time);
    return false;
  }
  if (property == "effector.sound.signal") return visit(value.sound_signal);
  for (const auto& number : kSoundAudioNumbers)
    if (property == number.id) return visit(value.sound_audio.*number.member);
  if (property == "effector.sound.audio.loop") return visit(value.sound_audio.loop);
  for (std::size_t i = 0; i < kSoundBandPrefixes.size(); ++i)
    if (property.starts_with(kSoundBandPrefixes[i]))
      return visit_sound_band(sound_audio_band(value.sound_audio, i), property.substr(kSoundBandPrefixes[i].size()), visit);
  return visit_sound_rhythm(value.sound, property, visit);
}

// Shared wire/UI names and Step-value bounds for every authored Sound enum.
template<class Enum> constexpr auto sound_enum_names() {
  using namespace std::literals;
  if constexpr (std::is_same_v<Enum, SoundSignal>)
    return std::array{"rhythm"sv, "audio"sv, "multiply"sv, "add"sv, "minimum"sv, "maximum"sv, "threshold_gate"sv, "event_gate"sv};
  else if constexpr (std::is_same_v<Enum, SoundAudioResponse>) return std::array{"rms"sv, "peak"sv, "transient"sv, "pitch"sv, "pitch_class"sv, "brightness"sv, "tonality"sv, "noise"sv};
  else if constexpr (std::is_same_v<Enum, SoundPitchClass>) return std::array{"c"sv, "cs"sv, "d"sv, "ds"sv, "e"sv, "f"sv, "fs"sv, "g"sv, "gs"sv, "a"sv, "as"sv, "b"sv};
  else if constexpr (std::is_same_v<Enum, SoundAudioChannel>) return std::array{"combined"sv, "left"sv, "right"sv, "difference"sv};
  else if constexpr (std::is_same_v<Enum, SoundBandDistribution>) return std::array{"uniform"sv, "linear"sv, "logarithmic"sv};
  else if constexpr (std::is_same_v<Enum, SoundBandOutput>)
    return std::array{"all"sv, "position"sv, "rotation"sv, "scale"sv, "color"sv, "opacity"sv, "value"sv, "source"sv};
  else if constexpr (std::is_same_v<Enum, SoundRhythmTiming>) return std::array{"bpm"sv, "map"sv};
  else if constexpr (std::is_same_v<Enum, SoundItemTiming>) return std::array{"together"sv, "wave"sv, "random"sv};
  else if constexpr (std::is_same_v<Enum, SoundRhythmUnit>) return std::array{"beats"sv, "bars"sv};
  else if constexpr (std::is_same_v<Enum, SoundRhythmMode>) return std::array{"spike"sv, "cycle"sv};
  else if constexpr (std::is_same_v<Enum, SoundPatternMode>) return std::array{"regular"sv, "steps"sv, "euclidean"sv};
  else if constexpr (std::is_same_v<Enum, SoundRetrigger>) return std::array{"restart"sv, "add"sv, "ignore"sv};
  else if constexpr (std::is_same_v<Enum, SoundRandomMode>) return std::array{"off"sv, "hold"sv, "blend"sv};
  else if constexpr (std::is_same_v<Enum, SoundRhythmScope>) return std::array{"events"sv, "phrase"sv, "phrase_pattern"sv, "sections"sv, "section_pattern"sv};
  else if constexpr (std::is_same_v<Enum, SoundSectionLabel>) return std::array{"intro"sv, "verse"sv, "chorus"sv, "breakdown"sv, "drop"sv, "outro"sv};
  else return std::array<std::string_view, 0>{};
}
template<class Enum> std::string sound_enum_name(Enum value) {
  const auto names = sound_enum_names<Enum>();
  const auto index = static_cast<std::size_t>(value);
  return index < names.size() ? std::string(names[index]) : std::string{};
}
template<class Enum> bool set_sound_enum(Enum& value, std::string_view text) {
  const auto names = sound_enum_names<Enum>();
  for (std::size_t i = 0; i < names.size(); ++i)
    if (names[i] == text) { value = static_cast<Enum>(i); return true; }
  return false;
}

} // namespace vecto::core
