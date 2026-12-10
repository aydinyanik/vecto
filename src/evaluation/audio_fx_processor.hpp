#pragma once
#include "vecto/core/audio_fx.hpp"
#include "audio_eq_processor.hpp"
#include "audio_wah_processor.hpp"
#include "audio_compressor_processor.hpp"
#include "audio_gate_processor.hpp"
#include "audio_delay_processor.hpp"
#include "audio_reverb_processor.hpp"
#include "audio_distortion_processor.hpp"
#include "audio_chorus_processor.hpp"
#include "audio_tremolo_processor.hpp"
#include "audio_phaser_processor.hpp"
#include "audio_vibrato_processor.hpp"
#include <limits>
#include <memory>

namespace vecto::core {
struct AnimationTrack;
class AudioProbeSampler;
struct AudioFxControl final {
  AudioEffect base;
  const AnimationTrack *gain{}, *enabled{}, *mode{}, *cutoff{}, *resonance{}, *balance{}, *width{};
  std::array<AudioEqControl, kAudioEqBandCount> eq{};
  AudioWahControl wah{};
  AudioCompressorControl compressor{};
  AudioGateControl gate{};
  AudioDelayControl delay{};
  AudioReverbControl reverb{};
  AudioDistortionControl distortion{};
  AudioChorusControl chorus{};
  AudioTremoloControl tremolo{};
  AudioPhaserControl phaser{};
  AudioVibratoControl vibrato{};
};
struct AudioFxRamp final {
  struct Effect {
    AudioEffectKind kind{};
    // Stereo uses from/to for balance [-1,1] and q_from/q_to for width [0,2].
    double from{}, to{}, q_from{}, q_to{}, wet_from{}, wet_to{}, mode_from{}, mode_to{};
    // Kind-specific controls share storage: adding Wah must not grow every
    // Gain/Filter/EQ control-window record or its synchronous copy cost.
    union {
      std::array<AudioEqRamp, kAudioEqBandCount> eq;
      AudioWahRamp wah;
      AudioCompressorRamp compressor;
      AudioGateRamp gate;
      AudioDelayRamp delay;
      AudioReverbRamp reverb;
      AudioDistortionRamp distortion;
      AudioChorusRamp chorus;
      AudioTremoloRamp tremolo;
      AudioPhaserRamp phaser;
      AudioVibratoRamp vibrato;
    };
    // Construct only the selected payload in ramp(); stateless controls never
    // initialize an unused four-band filter bank for every control sample.
    Effect() noexcept {}
  };
  std::array<Effect, kAudioEffectLimit> effects{};
  std::size_t count{};
  double wet_from{1.}, wet_to{1.};
};
struct AudioFxControls final {
  bool enabled{true};
  const AnimationTrack* enable{};
  std::vector<AudioFxControl> effects;
  Uuid tag;
  bool modulated{};
  [[nodiscard]] AudioFxRamp ramp(double frame, double step, bool first, std::uint32_t rate, AudioProbeSampler* = nullptr,
      std::span<AudioWahPhase> = {}, std::stop_token = {}, bool integrate = true) const;
};
[[nodiscard]] std::vector<AudioFxControls> compile_audio_fx(const Document&, const Uuid& owner);

// Worker-owned state, isolated per clip voice even for shared chain definitions.
// Histories remain warm during effect/chain bypass and downstream mute/gates.
struct AudioFxVoiceState final {
  struct Filter {
    std::array<double, 2> integrator1{}, integrator2{};
    double g{}, damping{};
    bool initialized{};
    AudioEqState eq{};
    AudioWahState wah{};
    AudioCompressorState compressor{};
    AudioGateState gate{};
    AudioDelayState delay{};
    AudioReverbState reverb{};
    AudioDistortionState distortion{};
    AudioChorusState chorus{};
    AudioTremoloState tremolo{};
    AudioPhaserState phaser{};
    AudioVibratoState vibrato{};
  };
  std::vector<Filter> filters;
  std::vector<std::pair<std::size_t, Filter>> carried;
  std::vector<std::shared_ptr<AudioProbeSampler>> probes;
  std::vector<std::vector<AudioWahPhase>> phases;
  double next_seconds{std::numeric_limits<double>::quiet_NaN()};
  double last_clip{-1.};
  std::uint32_t rate{};
  double tail_gate{1.};
  bool tail_cut{};
  void reset() noexcept;
};
[[nodiscard]] std::array<double, 2> process_audio_fx(std::span<const AudioFxRamp>,
    std::array<double, 2> input, double fraction, double smoothing, AudioFxVoiceState*) noexcept;
} // namespace vecto::core
