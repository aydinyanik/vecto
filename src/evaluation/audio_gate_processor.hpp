#pragma once
#include "vecto/core/audio_fx.hpp"

namespace vecto::core {
struct AnimationTrack;
class AudioProbeSampler;
struct AudioGateControl final { std::array<const AnimationTrack*, 6> numbers{}; };
struct AudioGateRamp final { AudioGateParameters from{}, to{}; double seconds{}; };
[[nodiscard]] AudioGateRamp audio_gate_ramp(const AudioEffect&, const AudioGateControl&,
    double frame, double step, std::uint32_t rate, AudioProbeSampler*);
struct AudioGateState final {
  AudioGateParameters smoothed{};
  double detector_db{}, below_seconds{}, attenuation_db{}, gain_reduction_db{};
  bool open{}, initialized{};
};
[[nodiscard]] std::array<double, 2> process_audio_gate(const AudioGateRamp&, std::array<double, 2>,
    double fraction, double smoothing, AudioGateState&) noexcept;
} // namespace vecto::core
