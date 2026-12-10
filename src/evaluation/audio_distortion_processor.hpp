#pragma once
#include "vecto/core/audio_fx.hpp"
#include <stop_token>

namespace vecto::core {
struct AnimationTrack;
class AudioProbeSampler;
struct AudioWahPhase;
struct AudioDistortionControl final {
  const AnimationTrack* type{};
  std::array<const AnimationTrack*, kAudioDistortionMembers.size()> numbers{};
  double start_frame{};
};
struct AudioDistortionRamp final {
  AudioDistortionParameters from{}, to{};
  std::uint32_t rate{48000};
  // Absolute clip-clock phase at this 32-sample control boundary. Rate follows
  // the piecewise-linear control clock, rather than a restartable DSP counter.
  double phase{}, previous_rate{8000.};
};
// Four causal 2x polyphase half-bands. Fixed storage, copied with the voice on
// worker handoff; no delay line, look-ahead, or processing-time allocation.
inline constexpr std::size_t kAudioDistortionStages = 4;
struct AudioDistortionState final {
  struct HalfBand { std::array<double, 12> memory{}; };
  struct Bank {
    std::array<HalfBand, kAudioDistortionStages> down{};
    double dc{}, tone{};
  };
  struct Channel {
    std::array<HalfBand, kAudioDistortionStages> up{};
    std::array<Bank, kAudioDistortionTypeLabels.size()> banks{};
    double held{};
  };
  std::array<Channel, 2> channels{};
  AudioDistortionParameters smooth{};
  std::array<double, kAudioDistortionTypeLabels.size()> weights{}, previous{};
  AudioDistortionType type{};
  unsigned transition{};
  double dc_alpha{}, dc_mix{};
  bool initialized{};
};
[[nodiscard]] AudioDistortionRamp audio_distortion_ramp(const AudioEffect&, const AudioDistortionControl&,
    double frame, double step, std::uint32_t rate, AudioProbeSampler*, AudioWahPhase* = nullptr,
    std::stop_token = {}, bool integrate = true);
[[nodiscard]] std::array<double, 2> process_audio_distortion(const AudioDistortionRamp&, std::array<double, 2>,
    double fraction, double smoothing, AudioDistortionState&) noexcept;
// Serial pole-settling budgets; zero Bias does not need the 20 Hz DC blocker.
[[nodiscard]] double audio_distortion_history(std::uint32_t rate, double tone, bool biased) noexcept;
} // namespace vecto::core
