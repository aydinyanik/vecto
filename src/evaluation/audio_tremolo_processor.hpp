#pragma once
#include "audio_delay_processor.hpp"
#include <stop_token>

namespace vecto::core {
struct AudioWahPhase;
struct AudioTremoloControl final {
  std::array<const AnimationTrack*, 4> numbers{};
  const AnimationTrack *mode{}, *shape{}, *sync{}, *division{};
  AudioDelayControl clock;
  double start_frame{};
  bool mono{};
};
struct AudioTremoloRamp final {
  AudioTremoloParameters from, to;
  double phase{}, beat_from{}, beat_to{}, seconds{32. / 48000.};
  bool synced{}, mono{};
};
struct AudioTremoloState final {
  AudioTremoloParameters smooth;
  std::array<double, 5> weights{}, fade_from{};
  std::array<double, 2> last_lfo{}, clock_from{};
  double pan{}, pan_from{};
  unsigned shape_remaining{}, mode_remaining{}, clock_remaining{};
  bool initialized{}, synced{};
};
[[nodiscard]] AudioTremoloRamp audio_tremolo_ramp(const AudioEffect&, const AudioTremoloControl&,
    double frame, double step, std::uint32_t rate, AudioProbeSampler*, AudioWahPhase*, std::stop_token, bool integrate = true);
[[nodiscard]] std::array<double, 2> process_audio_tremolo(const AudioTremoloRamp&, std::array<double, 2>,
    double fraction, double smoothing, AudioTremoloState&) noexcept;
} // namespace vecto::core
