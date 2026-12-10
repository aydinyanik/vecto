#pragma once
#include "vecto/core/audio_fx.hpp"

namespace vecto::core {
struct AnimationTrack;
class AudioProbeSampler;
struct AudioCompressorControl final {
  std::array<const AnimationTrack*, 7> numbers{};
  const AnimationTrack *stereo_link{}, *detection{};
};
struct AudioCompressorRamp final {
  AudioCompressorParameters from, to;
  double seconds{};
};
[[nodiscard]] AudioCompressorRamp audio_compressor_ramp(const AudioEffect&, const AudioCompressorControl&,
    double frame, double step, std::uint32_t rate, AudioProbeSampler*);
struct AudioCompressorState final {
  AudioCompressorParameters smoothed;
  // L, R, max(L,R). Both Peak/RMS and link choices stay warm through bypass.
  std::array<double, 3> energy{};
  std::array<std::array<double, 3>, 2> reduction{};
  std::array<double, 2> fade_gain{};
  double gain_reduction_db{};
  unsigned mode{}, fade_remaining{};
  bool initialized{};
};
[[nodiscard]] std::array<double, 2> process_audio_compressor(const AudioCompressorRamp&, std::array<double, 2>,
    double fraction, double smoothing, AudioCompressorState&) noexcept;
} // namespace vecto::core
