#pragma once
#include "vecto/core/audio_fx.hpp"
#include <memory>
#include <optional>

namespace vecto::core {
struct AnimationTrack;
struct AudioProbeCurve;
class AudioProbeSampler;
struct AudioDelayControl final {
  std::array<const AnimationTrack*, 4> numbers{};
  const AnimationTrack *sync{}, *division{}, *ping_pong{}, *tempo{}, *timing{}, *offset{};
  std::vector<const AnimationTrack*> beat_times;
  std::shared_ptr<const AudioProbeCurve> clock;
  double fps{24.}, capacity_seconds{2.};
  bool variable_clock{};
};
struct AudioDelayRamp final {
  AudioDelayParameters from, to;
  double seconds_from{}, seconds_to{}, rate{48000.};
};
struct AudioDelayState final {
  std::vector<std::array<double, 2>> line;
  std::size_t write{};
  std::array<double, 2> low{};
  double samples{}, feedback{}, high_cut{}, mix{}, ping{};
  bool initialized{};
  // Worker-only allocation, before the sample loop. Copies preserve ring history.
  void prepare(double seconds, std::uint32_t rate);
  void reset() noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept { return line.capacity() * sizeof(line.front()); }
};
void compile_audio_delay_clock(AudioDelayControl&, const Document&, const Uuid& owner);
// Same tempo source/animated timing as Delay, in presentation-clock beats.
[[nodiscard]] std::optional<double> audio_delay_beat_position(const AudioDelayControl&, double frame);
[[nodiscard]] AudioDelayRamp audio_delay_ramp(const AudioEffect&, const AudioDelayControl&,
    double frame, double step, std::uint32_t rate, AudioProbeSampler*);
[[nodiscard]] std::array<double, 2> process_audio_delay(const AudioDelayRamp&, std::array<double, 2>,
    double fraction, double smoothing, AudioDelayState&) noexcept;
} // namespace vecto::core
