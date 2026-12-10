#pragma once
#include "vecto/core/audio_fx.hpp"
#include "audio_fractional_delay.hpp"
#include <stop_token>

namespace vecto::core {
struct AnimationTrack;
struct AudioWahPhase;
class AudioProbeSampler;
struct AudioChorusControl final {
  std::array<const AnimationTrack*, 6> numbers{};
  const AnimationTrack *mode{}, *voices{};
  double start_frame{};
};
struct AudioChorusRamp final {
  AudioChorusParameters from, to;
  double phase{};
  std::uint32_t rate{48000};
};
struct AudioChorusState final {
  // Four chorus voice-count banks plus one flanger bank stay warm for Step edits.
  std::array<AudioFractionalDelay, 5> banks;
  std::array<double, 5> weights{}, fade_from{};
  AudioChorusParameters smooth;
  unsigned selected{}, fade_remaining{};
  bool initialized{};
  void prepare(std::uint32_t rate);
  void reset() noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept;
};
[[nodiscard]] AudioChorusRamp audio_chorus_ramp(const AudioEffect&, const AudioChorusControl&, double frame,
    double step, std::uint32_t rate, AudioProbeSampler*, AudioWahPhase*, std::stop_token, bool integrate = true);
// Delay trajectory in seconds. phase is the integrated absolute Rate in cycles.
[[nodiscard]] double audio_chorus_delay(const AudioChorusParameters&, double phase, unsigned voice, unsigned channel) noexcept;
[[nodiscard]] double audio_chorus_longest(const AudioChorusParameters&) noexcept;
[[nodiscard]] double audio_chorus_tail(double seconds, double feedback, std::uint32_t rate) noexcept;
[[nodiscard]] std::array<double, 2> process_audio_chorus(const AudioChorusRamp&, std::array<double, 2>,
    double fraction, double smoothing, AudioChorusState&) noexcept;
} // namespace vecto::core
