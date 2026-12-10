#include "audio_fx_tail.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
double audio_delay_tail(double seconds, double feedback, double high_cut) noexcept {
  const auto f = std::clamp(feedback * .01, 0., .95);
  // Include the first repeat and the geometric-sum bound for arbitrary bounded
  // input, not only a single impulse. A per-loop low-pass settling allowance
  // bounds its small residual too. Unity-DC one-pole/linear reads never amplify.
  const auto repeats = f == 0. ? 1. : 1. + std::ceil(std::log(kAudioTailFloor * (1. - f)) / std::log(f));
  const auto filter = f == 0. ? 0. : 16. / (2. * std::numbers::pi * std::max(200., high_cut));
  return std::min(kAudioDelayMaxTailSeconds, repeats * (seconds + filter));
}
double audio_fx_tail_seconds(std::span<const AudioFxControls> chains, double frame, std::uint32_t rate) {
  double result{};
  for (const auto& chain : chains) for (const auto& e : chain.effects) {
    // A chain or effect that is off for the whole clip (unkeyed Enabled) never rings on.
    if ((!chain.enabled && !chain.enable) || (!e.base.enabled && !e.enabled)) continue;
    if (e.base.kind == AudioEffectKind::vibrato) {
      const auto& c = e.vibrato;
      const bool dynamic = chain.modulated || c.shape || c.sync || c.division ||
          (e.base.vibrato.sync && (c.clock.variable_clock || c.clock.tempo || c.clock.timing)) ||
          std::ranges::any_of(c.numbers, [](const auto* t) { return t != nullptr; });
      // A delay-length tail does not decay: leave room for the shared end-of-tail fade
      // (one control step) so it never attenuates the last delayed samples.
      const auto history = dynamic ? kAudioVibratoMaxDelaySeconds + 3. / rate : audio_vibrato_history(
          audio_vibrato_ramp(e.base, c, frame, double(kAudioControlFrames) * c.clock.fps / rate, rate, nullptr, nullptr, {}, false));
      if (history > 0.) result += history + double(kAudioControlFrames) / rate;
      continue;
    }
    if (e.base.kind == AudioEffectKind::phaser) {
      const auto& c = e.phaser; const auto& p = e.base.phaser;
      const bool dynamic = chain.modulated || std::ranges::any_of(c.numbers, [](const auto* t) { return t != nullptr; });
      result += dynamic ? audio_phaser_tail(20., 20000., 95., rate) :
          audio_phaser_tail(p.low_frequency, p.high_frequency, p.feedback, rate);
      continue;
    }
    if (e.base.kind == AudioEffectKind::chorus) {
      const auto& c = e.chorus;
      const bool dynamic = chain.modulated || c.mode || c.voices ||
          std::ranges::any_of(c.numbers, [](const auto* t) { return t != nullptr; });
      result += dynamic ? audio_chorus_tail(.040, 95., rate) :
          audio_chorus_tail(audio_chorus_longest(e.base.chorus), e.base.chorus.feedback, rate);
      // Without feedback the tail is one delay pass, which does not decay before the end fade.
      if (!dynamic && e.base.chorus.feedback == 0.) result += double(kAudioControlFrames) / rate;
      continue;
    }
    if (e.base.kind == AudioEffectKind::reverb) {
      const bool dynamic = chain.modulated ||
          std::ranges::any_of(e.reverb.numbers, [](const auto* t) { return t != nullptr; });
      const auto& p = e.base.reverb;
      result += dynamic ? kAudioReverbMaxTailSeconds : audio_reverb_tail(p.decay, p.pre_delay, p.size);
      continue;
    }
    if (e.base.kind != AudioEffectKind::delay) continue;
    const auto& c = e.delay;
    const bool dynamic = chain.modulated || c.sync || c.division || c.tempo || c.timing ||
        std::ranges::any_of(c.numbers, [](const auto* t) { return t != nullptr; }) ||
        (e.base.delay.sync && c.variable_clock); // Beat maps can change interval at any time.
    if (dynamic) result += kAudioDelayMaxTailSeconds;
    else {
      const auto r = audio_delay_ramp(e.base, c, frame, 0., rate, nullptr);
      result += audio_delay_tail(r.seconds_from, r.from.feedback, r.from.high_cut);
    }
  }
  return result;
}
} // namespace vecto::core
