#pragma once
#include "vecto/core/audio_fx.hpp"

namespace vecto::core {
struct AnimationTrack;
struct AudioFxControls;
class AudioProbeSampler;
struct AudioEqControl final {
  const AnimationTrack *type{}, *frequency{}, *gain{}, *q{}, *enabled{};
};
struct AudioEqCoefficients final {
  double g{}, k{}, direct{1.}, band{}, low{};
};
struct AudioEqRamp final {
  AudioEqCoefficients from, to;
  double wet_from{}, wet_to{};
};
[[nodiscard]] std::array<AudioEqRamp, kAudioEqBandCount> audio_eq_ramp(const AudioEffect&,
    const std::array<AudioEqControl, kAudioEqBandCount>&, double frame, double step, bool first,
    std::uint32_t rate, AudioProbeSampler*);
// One TPT state per serial band; the caller retains it while bypassed.
struct AudioEqState final {
  std::array<double, 2> integrator1{}, integrator2{};
  AudioEqCoefficients coefficients;
  bool initialized{};
};
[[nodiscard]] std::array<double, 2> process_audio_eq(const AudioEqRamp&, std::array<double, 2>,
    double fraction, double smoothing, AudioEqState&) noexcept;
} // namespace vecto::core
