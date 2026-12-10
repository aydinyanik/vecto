#pragma once
#include "vecto/core/audio_fx.hpp"
#include <map>
#include <functional>
#include <stop_token>

namespace vecto::core {
struct AnimationTrack;
class AudioProbeSampler;
struct AudioWahControl final {
  const AnimationTrack* mode{};
  std::array<const AnimationTrack*, 11> numbers{};
  double start_frame{}, fps{24.};
};
// Worker-local memoization of a pure absolute-grid integral, never oscillator
// history. Entries can be discarded without changing phase or rendered PCM.
struct AudioWahPhase final {
  std::map<std::int64_t, double> blocks;
  std::uint32_t rate{};
  [[nodiscard]] std::size_t bytes() const noexcept;
};
// Worker-only pure integral of a piecewise-linear Rate on the absolute clip grid.
[[nodiscard]] double audio_lfo_phase(std::int64_t block, double start_frame, double step,
    std::uint32_t rate, const std::function<double(double)>& rate_at, AudioWahPhase*, std::stop_token);
struct AudioWahRamp final {
  AudioWahParameters from, to;
  AudioWahMode previous{AudioWahMode::lfo};
  double phase{}, seconds{};
};
[[nodiscard]] AudioWahRamp audio_wah_ramp(const AudioEffect&, const AudioWahControl&, double frame,
    double step, bool first, std::uint32_t rate, AudioProbeSampler*, AudioWahPhase*, std::stop_token, bool integrate = true);
struct AudioWahState final {
  struct Filter {
    std::array<double, 2> integrator1{}, integrator2{}, g{};
    double k{};
    bool initialized{};
  };
  std::array<Filter, 3> modes{};
  double envelope{};
  AudioWahMode mode{AudioWahMode::lfo}, fade_from{AudioWahMode::lfo};
  unsigned fade_remaining{};
  bool initialized{};
};
[[nodiscard]] std::array<double, 2> process_audio_wah(const AudioWahRamp&, std::array<double, 2>,
    double fraction, double smoothing, AudioWahState&) noexcept;
} // namespace vecto::core
