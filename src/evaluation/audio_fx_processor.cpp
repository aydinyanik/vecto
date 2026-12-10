#include "audio_fx_processor.hpp"
#include "audio_probe_sampler.hpp"
#include "audio_stereo_balance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/sound_audio.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
template<class T> T sampled(const AnimationTrack* track, double frame, T base) noexcept {
  if (track) if (const auto value = sample_track(*track, frame))
    if (const auto* typed = std::get_if<T>(&*value)) return *typed;
  return base;
}
const AnimationTrack* track(const Document& d, const Uuid& owner, const std::string& address) {
  const auto* result = d.find_raw_only_animation_track(owner, address);
  return result && result->enabled ? result : nullptr;
}
}
std::vector<AudioFxControls> compile_audio_fx(const Document& document, const Uuid& owner) {
  std::vector<AudioFxControls> result;
  for (const auto& id : audio_fx_chains(document, owner)) {
    const auto* tag = document.appearance.find_style_tag(id);
    const auto* definition = audio_fx_definition(document, id);
    auto& chain = result.emplace_back();
    chain.enabled = tag->enabled;
    chain.tag = id;
    chain.modulated = !audio_probes(document, owner).empty() &&
        std::ranges::any_of(definition->audio_fx->effects, [](const auto& effect) { return !effect.fields.empty(); });
    chain.enable = track(document, owner, audio_chain_address(id));
    for (const auto& effect : definition->audio_fx->effects) {
      const auto get = [&](std::string_view member) { return track(document, definition->id, audio_effect_address(effect.id, member)); };
      chain.effects.push_back({effect, get(effect.kind == AudioEffectKind::eq ? "output_gain" : "gain"), get("enabled"), get("mode"), get("cutoff"), get("resonance"),
          effect.kind == AudioEffectKind::stereo ? get("balance") : nullptr,
          effect.kind == AudioEffectKind::stereo ? get("width") : nullptr});
      if (effect.kind == AudioEffectKind::eq) for (std::size_t i = 0; i < kAudioEqBandCount; ++i) {
        const auto prefix = std::string(kAudioEqBandPrefixes[i]);
        chain.effects.back().eq[i] = {get(prefix + "type"), get(prefix + "frequency"), get(prefix + "gain"), get(prefix + "q"), get(prefix + "enabled")};
      }
      if (effect.kind == AudioEffectKind::wah) {
        auto& w = chain.effects.back().wah;
        w.mode = get("wah.mode");
        const auto specs = audio_fx_numbers(effect.kind);
        for (std::size_t n = 0; n < specs.size(); ++n) w.numbers[n] = get(specs[n].member);
        if (const auto* image = document.raster.find_image(owner); image && image->video)
          if (const auto* board = document.owning_artboard(owner)) {
            w.fps = board->timeline.fps; w.start_frame = image->video->start_seconds * w.fps;
          }
      }
      if (effect.kind == AudioEffectKind::compressor) {
        auto& c = chain.effects.back().compressor;
        c.stereo_link = get("compressor.stereo_link"); c.detection = get("compressor.detection");
        const auto specs = audio_fx_numbers(effect.kind);
        for (std::size_t n = 0; n < specs.size(); ++n) c.numbers[n] = get(specs[n].member);
      }
      if (effect.kind == AudioEffectKind::gate) {
        auto& c = chain.effects.back().gate;
        const auto specs = audio_fx_numbers(effect.kind);
        for (std::size_t n = 0; n < specs.size(); ++n) c.numbers[n] = get(specs[n].member);
      }
      if (effect.kind == AudioEffectKind::delay) {
        auto& c = chain.effects.back().delay;
        c.sync = get("delay.sync"); c.division = get("delay.division"); c.ping_pong = get("delay.ping_pong");
        const auto specs = audio_fx_numbers(effect.kind);
        for (std::size_t n = 0; n < specs.size(); ++n) c.numbers[n] = get(specs[n].member);
        compile_audio_delay_clock(c, document, owner);
        if (!effect.delay.sync && !c.sync) c.capacity_seconds = 2.;
      }
      if (effect.kind == AudioEffectKind::reverb) {
        auto& c = chain.effects.back().reverb;
        const auto specs = audio_fx_numbers(effect.kind);
        for (std::size_t n = 0; n < specs.size(); ++n) c.numbers[n] = get(specs[n].member);
      }
      if (effect.kind == AudioEffectKind::distortion) {
        auto& c = chain.effects.back().distortion; c.type = get("distortion.type");
        const auto specs = audio_fx_numbers(effect.kind);
        for (std::size_t n = 0; n < specs.size(); ++n) c.numbers[n] = get(specs[n].member);
        if (const auto* image = document.raster.find_image(owner); image && image->video)
          if (const auto* board = document.owning_artboard(owner)) c.start_frame = image->video->start_seconds * board->timeline.fps;
      }
      if (effect.kind == AudioEffectKind::phaser) {
        auto& c = chain.effects.back().phaser;
        c.stages = get("phaser.stages"); c.sync = get("phaser.sync"); c.division = get("phaser.division");
        const auto specs = audio_fx_numbers(effect.kind);
        for (std::size_t n = 0; n < specs.size(); ++n) c.numbers[n] = get(specs[n].member);
        compile_audio_delay_clock(c.clock, document, owner);
        if (const auto* image = document.raster.find_image(owner); image && image->video)
          c.start_frame = image->video->start_seconds * c.clock.fps;
      }
      if (effect.kind == AudioEffectKind::vibrato) {
        auto& c = chain.effects.back().vibrato;
        c.shape = get("vibrato.shape"); c.sync = get("vibrato.sync"); c.division = get("vibrato.division");
        const auto specs = audio_fx_numbers(effect.kind);
        for (std::size_t n = 0; n < specs.size(); ++n) c.numbers[n] = get(specs[n].member);
        compile_audio_delay_clock(c.clock, document, owner);
        if (const auto* image = document.raster.find_image(owner); image && image->video)
          c.start_frame = image->video->start_seconds * c.clock.fps;
      }
      if (effect.kind == AudioEffectKind::tremolo) {
        auto& c = chain.effects.back().tremolo;
        c.mode = get("tremolo.mode"); c.shape = get("tremolo.shape");
        c.sync = get("tremolo.sync"); c.division = get("tremolo.division");
        const auto specs = audio_fx_numbers(effect.kind);
        for (std::size_t n = 0; n < specs.size(); ++n) c.numbers[n] = get(specs[n].member);
        compile_audio_delay_clock(c.clock, document, owner);
        if (const auto* image = document.raster.find_image(owner); image && image->video) {
          c.start_frame = image->video->start_seconds * c.clock.fps;
          c.mono = image->audio_source && image->audio_source->channels == 1;
        }
      }
      if (effect.kind == AudioEffectKind::chorus) {
        auto& c = chain.effects.back().chorus;
        c.mode = get("chorus.mode"); c.voices = get("chorus.voices");
        const auto specs = audio_fx_numbers(effect.kind);
        for (std::size_t n = 0; n < c.numbers.size(); ++n) c.numbers[n] = get(specs[n].member);
        if (const auto* image = document.raster.find_image(owner); image && image->video)
          if (const auto* board = document.owning_artboard(owner)) c.start_frame = image->video->start_seconds * board->timeline.fps;
      }
    }
  }
  return result;
}
AudioFxRamp AudioFxControls::ramp(double frame, double step, bool first, std::uint32_t rate, AudioProbeSampler* probe,
    std::span<AudioWahPhase> phases, std::stop_token stop, bool integrate) const {
  AudioFxRamp result;
  const auto previous = first ? frame : frame - step;
  result.wet_from = sampled(enable, previous, enabled) ? 1. : 0.;
  result.wet_to = sampled(enable, frame, enabled) ? 1. : 0.;
  for (const auto& control : effects) {
    auto& e = result.effects[result.count++];
    e.kind = control.base.kind;
    e.wet_from = sampled(control.enabled, previous, control.base.enabled) ? 1. : 0.;
    e.wet_to = sampled(control.enabled, frame, control.base.enabled) ? 1. : 0.;
    if (e.kind == AudioEffectKind::gain || e.kind == AudioEffectKind::eq) {
      const bool eq = e.kind == AudioEffectKind::eq;
      const auto amplitude = [&](double at) {
        const auto db = std::clamp(sampled(control.gain, at, eq ? control.base.output_gain_db : control.base.gain_db), eq ? -24. : kAudioGainFloor, 24.);
        if (probe && !control.base.fields.empty()) return probe->value(control.base.id, eq ? "output_gain" : "gain", db, control.base.filter_mode, at);
        return db <= kAudioGainFloor ? 0. : std::pow(10., db / 20.);
      };
      e.from = amplitude(frame); e.to = amplitude(frame + step);
      if (eq) std::construct_at(&e.eq, audio_eq_ramp(control.base, control.eq, frame, step, first, rate, probe));
    } else if (e.kind == AudioEffectKind::stereo) {
      const auto value = [&](std::string_view member, const AnimationTrack* animation, double base, double at,
                             double minimum, double maximum) {
        auto number = sampled(animation, at, base);
        if (probe && !control.base.fields.empty()) number = probe->value(control.base.id, member, number, control.base.filter_mode, at);
        return std::clamp(number, minimum, maximum) / 100.;
      };
      e.from = value("balance", control.balance, control.base.balance_percent, frame, -100., 100.);
      e.to = value("balance", control.balance, control.base.balance_percent, frame + step, -100., 100.);
      e.q_from = value("width", control.width, control.base.width_percent, frame, 0., 200.);
      e.q_to = value("width", control.width, control.base.width_percent, frame + step, 0., 200.);
    } else if (e.kind == AudioEffectKind::wah) {
      std::construct_at(&e.wah, audio_wah_ramp(control.base, control.wah, frame, step, first, rate, probe,
          phases.empty() ? nullptr : &phases[result.count - 1], stop, integrate));
    } else if (e.kind == AudioEffectKind::compressor) {
      std::construct_at(&e.compressor, audio_compressor_ramp(control.base, control.compressor, frame, step, rate, probe));
    } else if (e.kind == AudioEffectKind::gate) {
      std::construct_at(&e.gate, audio_gate_ramp(control.base, control.gate, frame, step, rate, probe));
    } else if (e.kind == AudioEffectKind::delay) {
      std::construct_at(&e.delay, audio_delay_ramp(control.base, control.delay, frame, step, rate, probe));
    } else if (e.kind == AudioEffectKind::reverb) {
      std::construct_at(&e.reverb, audio_reverb_ramp(control.base, control.reverb, frame, step, rate, probe));
    } else if (e.kind == AudioEffectKind::distortion) {
      std::construct_at(&e.distortion, audio_distortion_ramp(control.base, control.distortion, frame, step, rate, probe,
          phases.empty() ? nullptr : &phases[result.count - 1], stop, integrate));
    } else if (e.kind == AudioEffectKind::vibrato) {
      std::construct_at(&e.vibrato, audio_vibrato_ramp(control.base, control.vibrato, frame, step, rate, probe,
          phases.empty() ? nullptr : &phases[result.count - 1], stop, integrate));
    } else if (e.kind == AudioEffectKind::phaser) {
      std::construct_at(&e.phaser, audio_phaser_ramp(control.base, control.phaser, frame, step, rate, probe,
          phases.empty() ? nullptr : &phases[result.count - 1], stop, integrate));
    } else if (e.kind == AudioEffectKind::tremolo) {
      std::construct_at(&e.tremolo, audio_tremolo_ramp(control.base, control.tremolo, frame, step, rate, probe,
          phases.empty() ? nullptr : &phases[result.count - 1], stop, integrate));
    } else if (e.kind == AudioEffectKind::chorus) {
      std::construct_at(&e.chorus, audio_chorus_ramp(control.base, control.chorus, frame, step, rate, probe,
          phases.empty() ? nullptr : &phases[result.count - 1], stop, integrate));
    } else {
      const auto coefficient = [&](double at) {
        auto hz = sampled(control.cutoff, at, control.base.cutoff_hz);
        const auto mode = static_cast<AudioFilterMode>(sampled(control.mode, at, static_cast<std::int64_t>(control.base.filter_mode)));
        if (probe && !control.base.fields.empty()) hz = probe->value(control.base.id, "cutoff", hz, mode, at);
        hz = std::min(std::clamp(hz, 20., 20000.), .45 * rate);
        return std::tan(std::numbers::pi * hz / rate);
      };
      e.from = coefficient(frame); e.to = coefficient(frame + step);
      const auto resonance = [&](double at) {
        auto q = sampled(control.resonance, at, control.base.resonance_q);
        if (probe && !control.base.fields.empty()) q = probe->value(control.base.id, "resonance", q, control.base.filter_mode, at);
        return 1. / std::clamp(q, .5, 10.);
      };
      e.q_from = resonance(frame); e.q_to = resonance(frame + step);
      const auto mode = static_cast<std::int64_t>(control.base.filter_mode);
      e.mode_from = double(sampled(control.mode, previous, mode));
      e.mode_to = double(sampled(control.mode, frame, mode));
    }
  }
  return result;
}
void AudioFxVoiceState::reset() noexcept {
  for (auto& filter : filters) {
    auto delay = std::move(filter.delay); delay.reset();
    auto reverb = std::move(filter.reverb); reverb.reset();
    auto chorus = std::move(filter.chorus); chorus.reset();
    auto vibrato = std::move(filter.vibrato); vibrato.reset();
    filter = {}; filter.delay = std::move(delay); filter.reverb = std::move(reverb); filter.chorus = std::move(chorus);
    filter.vibrato = std::move(vibrato);
  }
  next_seconds = std::numeric_limits<double>::quiet_NaN(); last_clip = -1.; rate = 0;
  tail_gate = 1.; tail_cut = false;
}
std::array<double, 2> process_audio_fx(std::span<const AudioFxRamp> chains,
    std::array<double, 2> input, double t, double smoothing, AudioFxVoiceState* state) noexcept {
  std::size_t filter_index{};
  for (const auto& chain : chains) {
    const auto dry_chain = input;
    for (std::size_t i = 0; i < chain.count; ++i) {
      const auto& e = chain.effects[i];
      const auto wet = std::lerp(e.wet_from, e.wet_to, t);
      if (e.kind == AudioEffectKind::gain) {
        const auto gain = std::lerp(1., std::lerp(e.from, e.to, t), wet);
        for (auto& sample : input) sample *= gain;
        continue;
      }
      if (e.kind == AudioEffectKind::stereo) {
        const auto balance = std::lerp(e.from, e.to, t), width = std::lerp(e.q_from, e.q_to, t);
        if (wet == 0. || (balance == 0. && width == 1.)) continue;
        auto stereo = input;
        if (width != 1. && input[0] != input[1]) {
          const auto mid = .5 * input[0] + .5 * input[1], side = (.5 * input[0] - .5 * input[1]) * width;
          stereo = {mid + side, mid - side};
        }
        stereo = audio_stereo_balance(stereo, balance);
        for (std::size_t c = 0; c < 2; ++c) input[c] = wet == 1. ? stereo[c] : std::lerp(input[c], stereo[c], wet);
        continue;
      }
      if (e.kind == AudioEffectKind::eq) {
        const auto dry = input;
        for (const auto& band : e.eq)
          input = process_audio_eq(band, input, t, smoothing, state->filters[filter_index++].eq);
        const auto gain = std::lerp(e.from, e.to, t);
        for (std::size_t c = 0; c < input.size(); ++c) {
          if (gain != 1.) input[c] *= gain;
          input[c] = wet == 0. ? dry[c] : wet == 1. ? input[c] : std::lerp(dry[c], input[c], wet);
        }
        continue;
      }
      if (e.kind == AudioEffectKind::wah) {
        const auto output = process_audio_wah(e.wah, input, t, smoothing, state->filters[filter_index++].wah);
        for (std::size_t c = 0; c < 2; ++c)
          if (wet != 0.) input[c] = wet == 1. ? output[c] : std::lerp(input[c], output[c], wet);
        continue;
      }
      if (e.kind == AudioEffectKind::compressor) {
        auto& compressor = state->filters[filter_index++].compressor;
        const auto output = process_audio_compressor(e.compressor, input, t, smoothing, compressor);
        if (wet == 0. || std::lerp(chain.wet_from, chain.wet_to, t) == 0.) compressor.gain_reduction_db = 0.;
        for (std::size_t c = 0; c < 2; ++c)
          if (wet != 0.) input[c] = wet == 1. ? output[c] : std::lerp(input[c], output[c], wet);
        continue;
      }
      if (e.kind == AudioEffectKind::gate) {
        auto& gate = state->filters[filter_index++].gate;
        const auto output = process_audio_gate(e.gate, input, t, smoothing, gate);
        if (wet == 0. || std::lerp(chain.wet_from, chain.wet_to, t) == 0.) gate.gain_reduction_db = 0.;
        for (std::size_t c = 0; c < 2; ++c)
          if (wet != 0.) input[c] = wet == 1. ? output[c] : std::lerp(input[c], output[c], wet);
        continue;
      }
      if (e.kind == AudioEffectKind::delay) {
        const auto output = process_audio_delay(e.delay, input, t, smoothing, state->filters[filter_index++].delay);
        for (std::size_t c = 0; c < 2; ++c)
          if (wet != 0.) input[c] = wet == 1. ? output[c] : std::lerp(input[c], output[c], wet);
        continue;
      }
      if (e.kind == AudioEffectKind::reverb) {
        const auto output = process_audio_reverb(e.reverb, input, t, smoothing, state->filters[filter_index++].reverb);
        for (std::size_t c = 0; c < 2; ++c)
          if (wet != 0.) input[c] = wet == 1. ? output[c] : std::lerp(input[c], output[c], wet);
        continue;
      }
      if (e.kind == AudioEffectKind::distortion) {
        const auto output = process_audio_distortion(e.distortion, input, t, smoothing, state->filters[filter_index++].distortion);
        for (std::size_t c = 0; c < input.size(); ++c) input[c] = std::lerp(input[c], output[c], wet);
        continue;
      }
      if (e.kind == AudioEffectKind::phaser) {
        const auto output = process_audio_phaser(e.phaser, input, t, smoothing, state->filters[filter_index++].phaser);
        for (std::size_t c = 0; c < 2; ++c)
          if (wet != 0.) input[c] = wet == 1. ? output[c] : std::lerp(input[c], output[c], wet);
        continue;
      }
      if (e.kind == AudioEffectKind::vibrato) {
        const auto output = process_audio_vibrato(e.vibrato, input, t, state->filters[filter_index++].vibrato);
        for (std::size_t c = 0; c < 2; ++c)
          if (wet != 0.) input[c] = wet == 1. ? output[c] : std::lerp(input[c], output[c], wet);
        continue;
      }
      if (e.kind == AudioEffectKind::tremolo) {
        const auto output = process_audio_tremolo(e.tremolo, input, t, smoothing, state->filters[filter_index++].tremolo);
        for (std::size_t c = 0; c < 2; ++c)
          if (wet != 0.) input[c] = wet == 1. ? output[c] : std::lerp(input[c], output[c], wet);
        continue;
      }
      if (e.kind == AudioEffectKind::chorus) {
        const auto output = process_audio_chorus(e.chorus, input, t, smoothing, state->filters[filter_index++].chorus);
        for (std::size_t c = 0; c < 2; ++c)
          if (wet != 0.) input[c] = wet == 1. ? output[c] : std::lerp(input[c], output[c], wet);
        continue;
      }
      auto& f = state->filters[filter_index++];
      const auto target_g = std::lerp(e.from, e.to, t), target_k = std::lerp(e.q_from, e.q_to, t);
      if (!f.initialized) { f.g = target_g; f.damping = target_k; f.initialized = true; }
      // 1 ms one-pole smoothing in the positive TPT coefficient domain. This
      // stays stable at Nyquist and during rapid cutoff/Q automation.
      f.g += smoothing * (target_g - f.g); f.damping += smoothing * (target_k - f.damping);
      const auto a1 = 1. / (1. + f.g * (f.g + f.damping));
      const auto a2 = f.g * a1, a3 = f.g * a2;
      for (std::size_t c = 0; c < 2; ++c) {
        // Zavalishin TPT state-variable filter, trapezoidal integrators (ZDF).
        const auto v3 = input[c] - f.integrator2[c];
        const auto band = a1 * f.integrator1[c] + a2 * v3;
        const auto low = f.integrator2[c] + a2 * f.integrator1[c] + a3 * v3;
        f.integrator1[c] = 2. * band - f.integrator1[c];
        f.integrator2[c] = 2. * low - f.integrator2[c];
        const auto high = input[c] - f.damping * band - low;
        input[c] = std::lerp(input[c], std::lerp(low, high, std::lerp(e.mode_from, e.mode_to, t)), wet);
      }
    }
    for (std::size_t c = 0; c < 2; ++c) input[c] = std::lerp(dry_chain[c], input[c], std::lerp(chain.wet_from, chain.wet_to, t));
  }
  return input;
}
} // namespace vecto::core
