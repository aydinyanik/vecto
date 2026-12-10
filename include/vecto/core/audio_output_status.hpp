#pragma once
#include <cstdint>

namespace vecto::core {
// Linear full-scale amplitudes; convert with 20*log10 for the UI (zero = silence).
// Flags describe the last consumed/rendered block; counters cannot miss short hits
// between UI polls. recent_peak holds the largest output peak for ~300 ms.
struct AudioOutputStatus final {
  bool reached_ceiling{}, clamped{};
  double input_peak{}, output_peak{}, recent_peak{};
  std::uint64_t ceiling_blocks{}, clamped_blocks{};
};
// Worker look-ahead, compensated by reading future PCM. No output time offset.
// The reconstruction filter also reads 16 future source frames.
inline constexpr double kAudioOutputLookaheadSeconds = .005;
inline constexpr double kAudioOutputReleaseSeconds = .100;
inline constexpr std::uint32_t kAudioOutputTruePeakRadius = 16;
[[nodiscard]] inline std::uint32_t audio_output_latency_frames(std::uint32_t rate) noexcept {
  return (rate + 199) / 200 + kAudioOutputTruePeakRadius;
}
} // namespace vecto::core
