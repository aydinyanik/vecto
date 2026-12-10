#include "audio_wah_processor.hpp"
#include "audio_probe_sampler.hpp"
#include "vecto/core/animation.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace vecto::core {
namespace {
constexpr std::array members{&AudioWahParameters::position, &AudioWahParameters::low_frequency,
    &AudioWahParameters::high_frequency, &AudioWahParameters::resonance, &AudioWahParameters::rate,
    &AudioWahParameters::depth, &AudioWahParameters::stereo_phase, &AudioWahParameters::sensitivity,
    &AudioWahParameters::attack, &AudioWahParameters::release, &AudioWahParameters::mix};
template<class T> T sample(const AnimationTrack* track, double frame, T base) {
  if (track) if (const auto value = sample_track(*track, frame))
    if (const auto* typed = std::get_if<T>(&*value)) return *typed;
  return base;
}
}
std::size_t AudioWahPhase::bytes() const noexcept {
  return sizeof(*this) + blocks.size() * (sizeof(std::pair<const std::int64_t, double>) + 4 * sizeof(void*));
}
AudioWahRamp audio_wah_ramp(const AudioEffect& e, const AudioWahControl& control, double frame,
    double step, bool first, std::uint32_t rate, AudioProbeSampler* probe, AudioWahPhase* cache, std::stop_token stop, bool integrate) {
  const auto specs = audio_fx_numbers(AudioEffectKind::wah);
  const auto number = [&](std::size_t n, double at) {
    auto v = sample(control.numbers[n], at, e.wah.*members[n]);
    if (probe && !e.fields.empty()) v = probe->value(e.id, specs[n].member, v, e.filter_mode, at);
    return std::clamp(v, specs[n].minimum, specs[n].maximum);
  };
  const auto mode = [&](double at) { return static_cast<AudioWahMode>(sample(control.mode, at, static_cast<std::int64_t>(e.wah.mode))); };
  AudioWahRamp result;
  for (std::size_t n = 0; n < members.size(); ++n) {
    result.from.*members[n] = number(n, frame); result.to.*members[n] = number(n, frame + step);
  }
  result.from.mode = result.to.mode = mode(frame); result.previous = mode(first ? frame : frame - step);
  result.seconds = double(kAudioControlFrames) / rate;
  if (!integrate) return result; // Pole/follower bounds do not depend on phase.
  const auto block = std::max<std::int64_t>(0, std::llround((frame - control.start_frame) / step));
  const bool driven = control.numbers[4] || (probe && std::ranges::any_of(e.fields, [](const auto& f) {
    return f.target_properties.empty() || std::ranges::find(f.target_properties, "wah.rate") != f.target_properties.end();
  }));
  if (!driven) { result.phase = std::fmod(double(block) * result.seconds * e.wah.rate, 1.); return result; }
  result.phase = audio_lfo_phase(block, control.start_frame, step, rate,
      [&](double at) { return number(4, at); }, cache, stop);
  return result;
}
double audio_lfo_phase(std::int64_t block, double start_frame, double step, std::uint32_t rate,
    const std::function<double(double)>& rate_at, AudioWahPhase* cache, std::stop_token stop) {
  const auto seconds = double(kAudioControlFrames) / rate;
  if (cache && cache->rate != rate) { cache->blocks.clear(); cache->rate = rate; }
  std::int64_t begin{}; double phase{};
  if (cache) {
    auto at = cache->blocks.upper_bound(block);
    if (at != cache->blocks.begin()) { --at; begin = at->first; phase = at->second; }
  }
  // Integrate the exact piecewise-linear control rate on the absolute clip grid.
  // Modulo after each interval makes the result independent of query partition.
  auto a = rate_at(start_frame + double(begin) * step);
  for (auto b = begin; b < block; ++b) {
    if ((b % 1024) == 0 && stop.stop_requested()) throw std::runtime_error("Audio LFO phase preparation cancelled");
    const auto next = rate_at(start_frame + double(b + 1) * step);
    phase = std::fmod(phase + .5 * (a + next) * seconds, 1.); a = next;
    // Sparse anchors plus recent blocks bound memory independently of clip length.
    if (cache && ((b + 1) % 1024 == 0)) cache->blocks[b + 1] = phase;
    if (cache && cache->blocks.size() > 128) cache->blocks.erase(cache->blocks.begin());
  }
  if (cache) {
    cache->blocks[block] = phase;
    if (cache->blocks.size() > 128) cache->blocks.erase(cache->blocks.begin());
  }
  return phase;
}
std::array<double, 2> process_audio_wah(const AudioWahRamp& r, std::array<double, 2> input,
    double t, double smoothing, AudioWahState& state) noexcept {
  const auto value = [&](double AudioWahParameters::* m) { return std::lerp(r.from.*m, r.to.*m, t); };
  const auto lo = std::min(value(&AudioWahParameters::low_frequency), value(&AudioWahParameters::high_frequency));
  const auto hi = std::max(value(&AudioWahParameters::low_frequency), value(&AudioWahParameters::high_frequency));
  const auto sample_seconds = r.seconds / kAudioControlFrames;
  const auto level = std::clamp(std::max(std::abs(input[0]), std::abs(input[1])) *
      std::pow(10., value(&AudioWahParameters::sensitivity) / 20.), 0., 1.);
  const auto ms = value(level > state.envelope ? &AudioWahParameters::attack : &AudioWahParameters::release);
  state.envelope += -std::expm1(-sample_seconds / (.001 * ms)) * (level - state.envelope);
  const auto phase = r.phase + r.seconds * (r.from.rate * t + .5 * (r.to.rate - r.from.rate) * t * t);
  const auto k = 1. / value(&AudioWahParameters::resonance);
  std::array<std::array<double, 2>, 3> output{};
  for (std::size_t mode = 0; mode < state.modes.size(); ++mode) {
    auto& f = state.modes[mode];
    f.k = f.initialized ? std::lerp(f.k, k, smoothing) : k;
    for (std::size_t c = 0; c < 2; ++c) {
      const auto lfo = .5 + .5 * value(&AudioWahParameters::depth) / 100. *
          std::sin(2. * std::numbers::pi * (phase + (c ? value(&AudioWahParameters::stereo_phase) / 360. : 0.)));
      const auto position = mode == 0 ? value(&AudioWahParameters::position) / 100. : mode == 1 ? lfo : state.envelope;
      const auto hz = std::exp(std::lerp(std::log(lo), std::log(hi), position));
      const auto g = std::tan(std::numbers::pi * std::min(hz * sample_seconds, .45));
      f.g[c] = f.initialized ? std::lerp(f.g[c], g, smoothing) : g;
      const auto a1 = 1. / (1. + f.g[c] * (f.g[c] + f.k)), a2 = f.g[c] * a1, a3 = f.g[c] * a2;
      const auto v3 = input[c] - f.integrator2[c];
      const auto band = a1 * f.integrator1[c] + a2 * v3;
      const auto low = f.integrator2[c] + a2 * f.integrator1[c] + a3 * v3;
      f.integrator1[c] = 2. * band - f.integrator1[c]; f.integrator2[c] = 2. * low - f.integrator2[c];
      output[mode][c] = f.k * band; // Unity peak band-pass, Q controls bandwidth.
    }
    f.initialized = true;
  }
  const auto mix = value(&AudioWahParameters::mix) / 100.;
  if (state.initialized && state.mode != r.from.mode && r.previous == r.from.mode) {
    state.fade_from = state.mode; state.fade_remaining = kAudioControlFrames;
  }
  state.mode = r.from.mode; state.initialized = true;
  const auto previous = state.fade_remaining ? state.fade_from : r.previous;
  const auto blend = state.fade_remaining ? 1. - double(state.fade_remaining--) / kAudioControlFrames : t;
  if (mix == 0.) return input;
  for (std::size_t c = 0; c < 2; ++c) {
    const auto wet = std::lerp(output[std::size_t(previous)][c], output[std::size_t(r.from.mode)][c], blend);
    input[c] = mix == 1. ? wet : std::lerp(input[c], wet, mix);
  }
  return input;
}
} // namespace vecto::core
