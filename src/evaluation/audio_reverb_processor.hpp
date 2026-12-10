#pragma once
#include "vecto/core/audio_fx.hpp"

namespace vecto::core {
struct AnimationTrack;
class AudioProbeSampler;
struct AudioReverbControl final {
  std::array<const AnimationTrack*, 6> numbers{};
};
struct AudioReverbRamp final {
  AudioReverbParameters from{}, to{};
  std::uint32_t rate{48000};
};
// Worker-owned, fixed maximum storage at a given sample rate. No allocation in DSP.
struct AudioReverbState final {
  struct Line {
    std::vector<double> samples;
    std::size_t write{};
    double length{}, low{}, gain{}, high{}, target_gain{}, target_high{};
  };
  std::array<Line, 8> lines;
  std::vector<std::array<double, 2>> pre;
  std::size_t write{};
  AudioReverbParameters smooth{};
  double pre_samples{}, alpha{};
  std::uint32_t rate{}, tick{};
  bool initialized{};
  void prepare(std::uint32_t);
  void reset() noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept;
};
[[nodiscard]] AudioReverbRamp audio_reverb_ramp(const AudioEffect&, const AudioReverbControl&,
    double frame, double step, std::uint32_t rate, AudioProbeSampler*);
[[nodiscard]] std::array<double, 2> process_audio_reverb(const AudioReverbRamp&, std::array<double, 2>,
    double fraction, double smoothing, AudioReverbState&) noexcept;
// Shared tail/history declaration: -90 dB plus bounded-input accumulation margin.
[[nodiscard]] double audio_reverb_tail(double decay, double pre_delay, double size) noexcept;
[[nodiscard]] double audio_reverb_longest(double size) noexcept;
} // namespace vecto::core
