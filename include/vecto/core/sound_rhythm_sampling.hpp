#pragma once
#include "vecto/core/sound_effector.hpp"
#include <span>

namespace vecto::core {
// Two pattern rotations also repeat an odd-length swung grid.
struct SoundRhythmSchedule final {
  std::array<double, 32> times{}, accents{};
  std::array<std::int64_t, 32> steps{};
  std::int64_t count{}, slots{};
  double period{};
  [[nodiscard]] double time(std::int64_t event) const;
  [[nodiscard]] std::int64_t last(double beat) const;
};
[[nodiscard]] SoundRhythmSchedule sound_rhythm_schedule(const SoundRhythmIntent&);
[[nodiscard]] double sound_rhythm_influence(const SoundRhythmIntent&, std::span<const SoundBeatMarker>,
    const std::vector<SplineProfilePoint>& envelope, double seconds, std::uint32_t member = 0,
    const SoundRhythmSchedule* prepared = nullptr);
} // namespace vecto::core
