#pragma once
#include "vecto/core/document_primitives.hpp"
#include <algorithm>
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kSoundBeatLimit = 4096;
inline constexpr double kSoundBeatGap = 0.001;
inline constexpr double kSoundBeatTimeLimit = 1'000'000.0;
inline constexpr std::string_view kSoundBeatPrefix = "effector.sound.beat.";
struct SoundBeatMarker final {
  Uuid id;
  double time{}; // Absolute scene seconds; ordinal is the authored quarter-note index.
  friend bool operator==(const SoundBeatMarker&, const SoundBeatMarker&) = default;
};
inline std::string sound_beat_property(const Uuid& id) {
  return std::string(kSoundBeatPrefix) + id.text() + ".time";
}
inline bool valid_sound_beats(std::span<const SoundBeatMarker> points) {
  if (points.empty()) return true;
  if (points.size() < 2 || points.size() > kSoundBeatLimit) return false;
  std::unordered_set<std::string> ids;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const auto& point = points[i];
    if (!is_uuid_v7(point.id.text()) || !ids.insert(point.id.text()).second ||
        !std::isfinite(point.time) || std::abs(point.time) > kSoundBeatTimeLimit ||
        (i && point.time - points[i - 1].time < kSoundBeatGap * (1.0 - 1e-7))) return false;
  }
  return true;
}
inline void bound_sampled_sound_beats(std::vector<SoundBeatMarker>& points) {
  double low = -kSoundBeatTimeLimit;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const double high = kSoundBeatTimeLimit - (points.size() - i - 1) * kSoundBeatGap;
    points[i].time = std::clamp(points[i].time, low, high);
    low = points[i].time + kSoundBeatGap;
  }
}
[[nodiscard]] double sound_map_beat_at(std::span<const SoundBeatMarker>, double seconds) noexcept;
[[nodiscard]] double sound_map_time_at(std::span<const SoundBeatMarker>, double beat) noexcept;

enum class SoundBeatMapOperation { replace, move, insert, remove, from_bpm };
struct SoundBeatMapEdit final {
  SoundBeatMapOperation operation{SoundBeatMapOperation::move};
  std::size_t index{};
  double time{};
  std::vector<double> times;
  bool source_time{};
  bool reset_phase{};
  bool interpolate{};
};
} // namespace vecto::core
