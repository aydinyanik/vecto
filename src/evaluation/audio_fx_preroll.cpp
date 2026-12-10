#include "audio_fx_preroll.hpp"
#include "audio_fx_tail.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
// Exact bilinear poles of s*s + k*s + 1. The decay minimum on a positive
// (g,k) rectangle occurs at a corner: for fixed k the interior extremum
// is a decay maximum; in k it is the critical-damping maximum.
double decay(double g, double k, double rate) {
  if (k < 2.) return .5 * rate * std::log1p(2. * g * k / (1. + g * g - g * k));
  const auto a = .5 * k + std::sqrt(.25 * k * k - 1.);
  const auto radius = std::max(std::abs((1. - g * a) / (1. + g * a)),
      std::abs((1. - g / a) / (1. + g / a)));
  return -rate * std::log(radius);
}
struct Stage {
  double low_g{INFINITY}, high_g{}, low_k{INFINITY}, high_k{}, limit{}, exponent{}, envelope{};
  double delay{}, feedback{}, high_cut{20000.};
  double reverb_decay{}, pre_delay{}, size_low{100.}, size_high{};
  bool reverb{};
  bool distortion{}, biased{};
  double tone{20000.};
  bool recirculating{};
  bool chorus{};
  bool phaser{};
  bool vibrato{};
  double phaser_low{20000.}, phaser_high{20.};
  bool enabled{};
  void add(double g, double k, bool wet) {
    low_g = std::min(low_g, g); high_g = std::max(high_g, g);
    low_k = std::min(low_k, k); high_k = std::max(high_k, k); enabled |= wet;
  }
  double seconds(double rate) const {
    if (!enabled) return 0.;
    if (phaser) return audio_phaser_tail(phaser_low, phaser_high, feedback, static_cast<std::uint32_t>(rate));
    if (chorus) return audio_chorus_tail(delay, feedback, static_cast<std::uint32_t>(rate));
    if (distortion) return audio_distortion_history(static_cast<std::uint32_t>(rate), tone, biased);
    if (reverb) return std::max(audio_reverb_tail(reverb_decay, pre_delay, size_low),
        audio_reverb_tail(reverb_decay, pre_delay, size_high));
    if (recirculating) return audio_delay_tail(delay, feedback, high_cut);
    if (limit == 0.) return envelope;
    const auto slow = std::min({decay(low_g, low_k, rate), decay(low_g, high_k, rate),
        decay(high_g, low_k, rate), decay(high_g, high_k, rate)});
    return std::min(limit, exponent / slow) + envelope;
  }
};
bool varying(const AudioFxControls& c) {
  if (c.modulated || c.enable) return true;
  for (const auto& e : c.effects) {
    if (e.base.kind == AudioEffectKind::vibrato && (e.vibrato.shape || e.vibrato.sync || e.vibrato.division ||
        (e.base.vibrato.sync && (e.vibrato.clock.variable_clock || e.vibrato.clock.tempo || e.vibrato.clock.timing)) ||
        std::ranges::any_of(e.vibrato.numbers, [](const auto* t) { return t != nullptr; }))) return true;
    if (e.base.kind == AudioEffectKind::phaser &&
        std::ranges::any_of(e.phaser.numbers, [](const auto* t) { return t != nullptr; })) return true;
    if (e.base.kind == AudioEffectKind::chorus && (e.chorus.mode || e.chorus.voices ||
        std::ranges::any_of(e.chorus.numbers, [](const auto* t) { return t != nullptr; }))) return true;
    if (e.enabled || e.mode || e.cutoff || e.resonance) return true;
    if (e.base.kind == AudioEffectKind::wah && (e.base.wah.mode != AudioWahMode::manual || e.wah.mode ||
        std::ranges::any_of(e.wah.numbers, [](const auto* t) { return t != nullptr; }))) return true;
    if (e.base.kind == AudioEffectKind::compressor && (e.compressor.stereo_link || e.compressor.detection ||
        std::ranges::any_of(e.compressor.numbers, [](const auto* t) { return t != nullptr; }))) return true;
    if (e.base.kind == AudioEffectKind::gate &&
        std::ranges::any_of(e.gate.numbers, [](const auto* t) { return t != nullptr; })) return true;
    if (e.base.kind == AudioEffectKind::delay && (e.delay.sync || e.delay.division || e.delay.tempo || e.delay.timing ||
        (e.base.delay.sync && e.delay.variable_clock) ||
        std::ranges::any_of(e.delay.numbers, [](const auto* t) { return t != nullptr; }))) return true;
    if (e.base.kind == AudioEffectKind::reverb &&
        std::ranges::any_of(e.reverb.numbers, [](const auto* t) { return t != nullptr; })) return true;
    if (e.base.kind == AudioEffectKind::distortion && (e.distortion.type ||
        std::ranges::any_of(e.distortion.numbers, [](const auto* t) { return t != nullptr; }))) return true;
    for (const auto& b : e.eq) if (b.type || b.frequency || b.gain || b.q || b.enabled) return true;
  }
  return false;
}
}
double audio_fx_preroll(std::span<const AudioFxControls> controls, std::uint32_t rate,
    double available, std::int64_t last_block, const AudioFxHistorySample& sample, unsigned grid_frames) {
  if (available <= 0.) return 0.;
  std::vector<Stage> stages;
  double maximum{};
  const auto g = std::tan(std::numbers::pi * std::min(20., .45 * rate) / rate);
  for (const auto& c : controls) for (const auto& e : c.effects) {
    if (e.base.kind == AudioEffectKind::vibrato) {
      stages.emplace_back().vibrato = true; maximum += kAudioVibratoMaxDelaySeconds + 3. / rate; continue;
    }
    if (e.base.kind == AudioEffectKind::phaser) {
      stages.emplace_back().phaser = true; maximum += kAudioPhaserMaxTailSeconds; continue;
    }
    if (e.base.kind == AudioEffectKind::tremolo) {
      auto& s = stages.emplace_back(); s.envelope = .032; s.enabled = true; maximum += .032; continue;
    }
    if (e.base.kind == AudioEffectKind::chorus) {
      stages.emplace_back().chorus = true; maximum += kAudioChorusMaxTailSeconds; continue;
    }
    if (e.base.kind == AudioEffectKind::distortion) {
      stages.emplace_back().distortion = true; maximum += audio_distortion_history(rate, 500., true) + .032; continue;
    }
    if (e.base.kind == AudioEffectKind::reverb) {
      stages.emplace_back().reverb = true; maximum += kAudioReverbMaxTailSeconds; continue;
    }
    if (e.base.kind == AudioEffectKind::delay) {
      stages.emplace_back().recirculating = true; maximum += kAudioDelayMaxTailSeconds; continue;
    }
    if (e.base.kind == AudioEffectKind::compressor) {
      stages.emplace_back(); maximum += 64.; continue;
    }
    if (e.base.kind == AudioEffectKind::gate) {
      stages.emplace_back(); maximum += audio_effect_preroll(AudioEffectKind::gate); continue;
    }
    const bool wah = e.base.kind == AudioEffectKind::wah;
    const auto count = e.base.kind == AudioEffectKind::filter || wah ? 1u : e.base.kind == AudioEffectKind::eq ? 4u : 0u;
    for (unsigned i = 0; i < count; ++i) {
      Stage s; s.limit = wah ? 8. : count == 1 ? 4. : 32.;
      s.exponent = s.limit * decay(g, wah ? .05 : count == 1 ? .1 : 1. / (18. * std::pow(10., 24. / 40.)), rate);
      maximum += s.limit + (wah ? 64. : 0.); stages.push_back(s);
    }
  }
  if (stages.empty()) return 0.;
  maximum = std::min(maximum, available);
  const auto dynamic = std::ranges::any_of(controls, varying);
  std::array<AudioFxRamp, kAudioChainLimit> ramps;
  auto scanned = last_block + 1;
  double history{};
  for (;;) {
    const auto first = last_block - static_cast<std::int64_t>(std::ceil(history * rate / grid_frames));
    for (auto block = scanned - 1; block >= first; --block) {
      if (!sample(block, std::span(ramps).first(controls.size()))) continue;
      std::size_t slot{};
      for (std::size_t c = 0; c < controls.size(); ++c) {
        const auto& chain = ramps[c]; const bool chain_on = chain.wet_from > 0. || chain.wet_to > 0.;
        for (std::size_t e = 0; e < chain.count; ++e) {
          const auto& effect = chain.effects[e];
          const bool on = chain_on && (effect.wet_from > 0. || effect.wet_to > 0.);
          if (effect.kind == AudioEffectKind::vibrato) {
            auto& s = stages[slot++]; s.enabled |= on;
            s.envelope = std::max(s.envelope, audio_vibrato_history(effect.vibrato));
          } else if (effect.kind == AudioEffectKind::phaser) {
            auto& s = stages[slot++]; const auto& r = effect.phaser;
            s.enabled |= on && (r.from.mix > 0. || r.to.mix > 0.);
            for (const auto& p : {r.from, r.to}) {
              s.phaser_low = std::min({s.phaser_low, p.low_frequency, p.high_frequency});
              s.phaser_high = std::max({s.phaser_high, p.low_frequency, p.high_frequency});
              s.feedback = std::max(s.feedback, std::abs(p.feedback));
            }
          } else if (effect.kind == AudioEffectKind::tremolo) {
            ++slot; // Only the 1 ms control smoothers and 32-sample transitions have history.
          } else if (effect.kind == AudioEffectKind::filter) {
            auto& s = stages[slot++];
            s.add(effect.from, effect.q_from, on); s.add(effect.to, effect.q_to, on);
          } else if (effect.kind == AudioEffectKind::wah) {
            auto& s = stages[slot++]; const auto& w = effect.wah;
            const bool wet = on && (w.from.mix > 0. || w.to.mix > 0.);
            for (const auto& p : {w.from, w.to}) {
              // All three mode banks stay warm. Sweeps are bounded by their
              // endpoints, including Low/High crossing inside a control ramp.
              for (const auto hz : {p.low_frequency, p.high_frequency})
                s.add(std::tan(std::numbers::pi * std::min(hz, .45 * rate) / rate), 1. / p.resonance, wet);
              if (wet && (w.previous == AudioWahMode::envelope || w.from.mode == AudioWahMode::envelope))
                s.envelope = std::max(s.envelope, .032 * std::max(p.attack, p.release));
            }
          } else if (effect.kind == AudioEffectKind::chorus) {
            auto& s = stages[slot++]; const auto& r = effect.chorus;
            s.enabled |= on && (r.from.mix > 0. || r.to.mix > 0.);
            // Delay is clamped per mode. Animated parameters may pass the maximum
            // excursion between endpoints; use the complete range in that case.
            s.delay = dynamic ? .040 : std::max(audio_chorus_longest(r.from), audio_chorus_longest(r.to));
            s.feedback = std::max({s.feedback, std::abs(r.from.feedback), std::abs(r.to.feedback)});
          } else if (effect.kind == AudioEffectKind::distortion) {
            auto& s = stages[slot++]; const auto& r = effect.distortion;
            s.enabled |= on && (r.from.mix > 0. || r.to.mix > 0.);
            s.tone = std::min({s.tone, r.from.tone, r.to.tone});
            s.biased |= r.from.bias != 0. || r.to.bias != 0.;
          } else if (effect.kind == AudioEffectKind::reverb) {
            auto& s = stages[slot++]; const auto& r = effect.reverb;
            s.enabled |= on && (r.from.mix > 0. || r.to.mix > 0.);
            s.reverb_decay = std::max({s.reverb_decay, r.from.decay, r.to.decay});
            s.pre_delay = std::max({s.pre_delay, r.from.pre_delay, r.to.pre_delay});
            s.size_low = std::min({s.size_low, r.from.size, r.to.size});
            s.size_high = std::max({s.size_high, r.from.size, r.to.size});
          } else if (effect.kind == AudioEffectKind::delay) {
            auto& s = stages[slot++]; const auto& r = effect.delay;
            s.enabled |= varying(controls[c]) || (on && (r.from.mix > 0. || r.to.mix > 0.));
            s.delay = std::max({s.delay, r.seconds_from, r.seconds_to});
            s.feedback = std::max({s.feedback, r.from.feedback, r.to.feedback});
            s.high_cut = std::min({s.high_cut, r.from.high_cut, r.to.high_cut});
          } else if (effect.kind == AudioEffectKind::compressor) {
            auto& s = stages[slot++]; const auto& r = effect.compressor;
            const bool wet = on && (r.from.mix > 0. || r.to.mix > 0.) && (r.from.ratio > 1. || r.to.ratio > 1.);
            s.enabled |= wet;
            // Bound all warm detector/gain banks, including a later RMS switch.
            for (const auto& p : {r.from, r.to})
              s.envelope = std::max(s.envelope, 32. * std::max({.001 * p.attack, .001 * p.release, kAudioCompressorRmsSeconds}));
          } else if (effect.kind == AudioEffectKind::gate) {
            auto& s = stages[slot++]; const auto& r = effect.gate;
            s.enabled |= on && (r.from.range > 0. || r.to.range > 0.);
            // Bound Hold and log-gain settling. A hysteresis latch in an
            // unbroken deadband cannot be reconstructed by finite pre-roll.
            for (const auto& p : {r.from, r.to})
              s.envelope = std::max(s.envelope, .001 * p.hold + .032 * std::max(p.attack, p.release));
          } else if (effect.kind == AudioEffectKind::eq) for (const auto& band : effect.eq) {
            auto& s = stages[slot++]; const bool wet = on && (band.wet_from > 0. || band.wet_to > 0.);
            s.add(band.from.g, band.from.k, wet); s.add(band.to.g, band.to.k, wet);
          }
        }
      }
      if (!dynamic) break;
    }
    scanned = first;
    double needed{};
    for (const auto& s : stages) {
      auto seconds = s.seconds(rate);
      // A moving read head can retain a past larger delay while slewing down.
      if (dynamic && s.recirculating && seconds > 0.) seconds = std::min(kAudioDelayMaxTailSeconds,
          seconds + s.delay / kAudioDelaySlew);
      if (dynamic && s.reverb && seconds > 0.) seconds = std::min(kAudioReverbMaxTailSeconds,
          seconds + std::max(.001 * s.pre_delay, audio_reverb_longest(s.size_high)) / kAudioReverbSlew);
      needed += seconds;
    }
    // 32 time constants bound uncertainty in the 1 ms coefficient smoother
    // entering a sampled window (<1.3e-14 of the legal coefficient range).
    if (dynamic && needed > 0. && std::ranges::any_of(stages, [](const auto& s) { return !s.vibrato; })) needed += .032;
    needed = std::min(needed, maximum);
    if (!dynamic || needed <= history) return needed;
    history = needed;
  }
}
} // namespace vecto::core
