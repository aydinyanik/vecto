#pragma once
#include "audio_delay_processor.hpp"
#include "audio_fractional_delay.hpp"
#include <stop_token>

namespace vecto::core {
struct AudioWahPhase;
struct AudioVibratoControl final {
  std::array<const AnimationTrack*, 3> numbers{};
  const AnimationTrack *shape{}, *sync{}, *division{};
  AudioDelayControl clock;
  double start_frame{};
};
struct AudioVibratoRamp final {
  AudioVibratoParameters from, to;
  double phase{}, beat_from{}, beat_to{}, seconds{32. / 48000.};
  std::uint32_t rate{48000};
  bool clock_valid{};
};
struct AudioVibratoState final {
  AudioFractionalDelay delay;
  void prepare(std::uint32_t rate);
  void reset() noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept;
};
[[nodiscard]] AudioVibratoRamp audio_vibrato_ramp(const AudioEffect&, const AudioVibratoControl&,
    double frame, double step, std::uint32_t rate, AudioProbeSampler*, AudioWahPhase*, std::stop_token, bool integrate = true);
// Seconds of causal history, including the cubic reader's two older neighbours.
[[nodiscard]] double audio_vibrato_history(const AudioVibratoRamp&) noexcept;
[[nodiscard]] std::array<double, 2> process_audio_vibrato(const AudioVibratoRamp&, std::array<double, 2>,
    double fraction, AudioVibratoState&) noexcept;
}
