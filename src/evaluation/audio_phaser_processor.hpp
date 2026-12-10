#pragma once
#include "audio_delay_processor.hpp"
#include <stop_token>

namespace vecto::core {
struct AudioWahPhase;
struct AudioPhaserControl final {
  std::array<const AnimationTrack*, 7> numbers{};
  const AnimationTrack *stages{}, *sync{}, *division{};
  AudioDelayControl clock;
  double start_frame{};
};
struct AudioPhaserRamp final {
  AudioPhaserParameters from, to;
  double phase{}, beat_from{}, beat_to{};
  std::uint32_t rate{48000};
  bool synced{};
};
struct AudioPhaserState final {
  // Independent warm banks preserve feedback history across Stage Step edits.
  std::array<std::array<std::array<double, 2>, 12>, 5> banks{};
  std::array<double, 5> weights{}, fade_from{};
  std::array<double, 2> g{}, last_lfo{}, clock_from{};
  AudioPhaserParameters smooth;
  unsigned stage_remaining{}, clock_remaining{};
  bool initialized{}, synced{};
};
[[nodiscard]] AudioPhaserRamp audio_phaser_ramp(const AudioEffect&, const AudioPhaserControl&, double frame,
    double step, std::uint32_t rate, AudioProbeSampler*, AudioWahPhase*, std::stop_token, bool integrate = true);
// Includes every warm bank, bounded-input feedback accumulation and smoother settling.
[[nodiscard]] double audio_phaser_tail(double low, double high, double feedback, std::uint32_t rate) noexcept;
[[nodiscard]] std::array<double, 2> process_audio_phaser(const AudioPhaserRamp&, std::array<double, 2>,
    double fraction, double smoothing, AudioPhaserState&) noexcept;
} // namespace vecto::core
