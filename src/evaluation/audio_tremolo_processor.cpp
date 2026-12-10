#include "audio_tremolo_processor.hpp"
#include "audio_probe_sampler.hpp"
#include "audio_stereo_balance.hpp"
#include "audio_wah_processor.hpp"
#include "vecto/core/animation.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
template<class T> T sample(const AnimationTrack* track, double frame, T base) {
  if (track) if (const auto value = sample_track(*track, frame))
    if (const auto* typed = std::get_if<T>(&*value)) return *typed;
  return base;
}
double wave(AudioTremoloShape shape, double phase, double hz) noexcept {
  const auto p = phase - std::floor(phase);
  if (shape == AudioTremoloShape::sine) return std::sin(2. * std::numbers::pi * p);
  if (shape == AudioTremoloShape::triangle) return 1. - 4. * std::abs(p - .5);
  // Analytic phase-domain box smoothing: 2 ms full-width edges, centred on
  // discontinuities. Stateless, including at seeks. Very fast Beat Maps can
  // span several cycles in 2 ms; integrate the periodic wave in that case.
  const auto width = std::max(.002 * std::abs(hz), 1e-9), half = .5 * width;
  if (width > .5) {
    const auto primitive = [&](double x) {
      const auto u = x - std::floor(x);
      if (shape == AudioTremoloShape::square) return std::min(u, 1. - u);
      return (shape == AudioTremoloShape::saw_up ? 1. : -1.) * (u * u - u);
    };
    return (primitive(p + half) - primitive(p - half)) / width;
  }
  if (shape == AudioTremoloShape::square) {
    if (p < half) return 2. * p / width;
    if (p > 1. - half) return 2. * (p - 1.) / width;
    if (std::abs(p - .5) < half) return -2. * (p - .5) / width;
    return p < .5 ? 1. : -1.;
  }
  auto saw = 2. * p - 1.;
  if (p < half) saw += 1. - 2. * p / width;
  else if (p > 1. - half) saw -= 1. - 2. * (1. - p) / width;
  return shape == AudioTremoloShape::saw_up ? saw : -saw;
}
}
AudioTremoloRamp audio_tremolo_ramp(const AudioEffect& e, const AudioTremoloControl& c,
    double frame, double step, std::uint32_t rate, AudioProbeSampler* probe, AudioWahPhase* cache,
    std::stop_token stop, bool integrate) {
  const auto specs = audio_fx_numbers(e.kind);
  const auto number = [&](std::size_t n, double at) {
    auto v = sample(c.numbers[n], at, e.tremolo.*kAudioTremoloMembers[n]);
    if (probe && !e.fields.empty()) v = probe->value(e.id, specs[n].member, v, e.filter_mode, at);
    return std::clamp(v, specs[n].minimum, specs[n].maximum);
  };
  const auto at = [&](double time) {
    auto p = e.tremolo;
    for (std::size_t n = 0; n < kAudioTremoloMembers.size(); ++n) p.*kAudioTremoloMembers[n] = number(n, time);
    p.mode = static_cast<AudioTremoloMode>(sample(c.mode, time, static_cast<std::int64_t>(p.mode)));
    p.shape = static_cast<AudioTremoloShape>(sample(c.shape, time, static_cast<std::int64_t>(p.shape)));
    p.sync = sample(c.sync, time, p.sync);
    p.division = static_cast<AudioDelayDivision>(sample(c.division, time, static_cast<std::int64_t>(p.division)));
    return p;
  };
  AudioTremoloRamp r; r.from = at(frame); r.to = at(frame + step); r.mono = c.mono;
  r.seconds = double(kAudioControlFrames) / rate;
  if (!integrate) return r;
  if (r.from.sync) {
    const auto a = audio_delay_beat_position(c.clock, frame), b = audio_delay_beat_position(c.clock, frame + step);
    if (a && b) { r.beat_from = *a; r.beat_to = *b; r.synced = true; }
  }
  // Keep free Rate's absolute integral available even while Sync is active.
  const auto block = std::max<std::int64_t>(0, std::llround((frame - c.start_frame) / step));
  const bool driven = c.numbers[0] || (probe && std::ranges::any_of(e.fields, [](const auto& f) {
    return f.target_properties.empty() || std::ranges::find(f.target_properties, "tremolo.rate") != f.target_properties.end();
  }));
  r.phase = driven ? audio_lfo_phase(block, c.start_frame, step, rate,
      [&](double time) { return number(0, time); }, cache, stop) : std::fmod(double(block) * r.seconds * e.tremolo.rate, 1.);
  return r;
}
std::array<double, 2> process_audio_tremolo(const AudioTremoloRamp& r, std::array<double, 2> input,
    double t, double smoothing, AudioTremoloState& s) noexcept {
  const auto& p = r.from;
  if (!s.initialized) {
    s.smooth = p; s.weights[std::size_t(p.shape)] = 1.; s.synced = r.synced;
    s.pan = p.mode == AudioTremoloMode::auto_pan ? 1. : 0.; s.initialized = true;
  }
  if (s.smooth.shape != p.shape) { s.fade_from = s.weights; s.shape_remaining = kAudioControlFrames; s.smooth.shape = p.shape; }
  if (s.smooth.mode != p.mode) { s.pan_from = s.pan; s.mode_remaining = kAudioControlFrames; s.smooth.mode = p.mode; }
  if (s.synced != r.synced || (r.synced && s.smooth.division != p.division)) {
    s.clock_from = s.last_lfo; s.clock_remaining = kAudioControlFrames;
    s.synced = r.synced; s.smooth.division = p.division;
  }
  for (const auto m : {&AudioTremoloParameters::depth, &AudioTremoloParameters::phase, &AudioTremoloParameters::stereo_phase}) {
    const auto target = std::lerp(p.*m, r.to.*m, t);
    s.smooth.*m += smoothing * (target - s.smooth.*m);
    if (std::abs(target - s.smooth.*m) < 1e-12) s.smooth.*m = target;
  }
  if (s.shape_remaining) {
    const auto blend = double(kAudioControlFrames - --s.shape_remaining) / kAudioControlFrames;
    for (std::size_t i = 0; i < s.weights.size(); ++i) s.weights[i] = std::lerp(s.fade_from[i], i == std::size_t(p.shape) ? 1. : 0., blend);
  }
  if (s.mode_remaining) s.pan = std::lerp(s.pan_from, p.mode == AudioTremoloMode::auto_pan ? 1. : 0.,
      double(kAudioControlFrames - --s.mode_remaining) / kAudioControlFrames);
  const auto division = kAudioDelayDivisionBeats[std::size_t(p.division)];
  const auto phase = r.synced ? std::lerp(r.beat_from, r.beat_to, t) / division :
      r.phase + r.seconds * (p.rate * t + .5 * (r.to.rate - p.rate) * t * t);
  const auto hz = r.synced ? (r.beat_to - r.beat_from) / (r.seconds * division) : std::lerp(p.rate, r.to.rate, t);
  std::array<double, 2> lfo{};
  for (std::size_t c = 0; c < lfo.size(); ++c) {
    const auto offset = (s.smooth.phase + (c ? s.smooth.stereo_phase : 0.)) / 360.;
    for (std::size_t i = 0; i < s.weights.size(); ++i)
      if (s.weights[i] != 0.) lfo[c] += s.weights[i] * wave(static_cast<AudioTremoloShape>(i), phase + offset, hz);
  }
  if (s.clock_remaining) {
    const auto blend = double(kAudioControlFrames - --s.clock_remaining) / kAudioControlFrames;
    for (std::size_t c = 0; c < lfo.size(); ++c) lfo[c] = std::lerp(s.clock_from[c], lfo[c], blend);
  }
  s.last_lfo = lfo;
  const auto depth = s.smooth.depth / 100.;
  if (depth == 0.) return input;
  const auto position = depth * lfo[0];
  auto pan = input;
  if (r.mono) {
    // Compensated constant power: centre is unity on duplicated mono, so Depth
    // zero is dry and L²+R² remains the dry power at every position.
    const auto angle = (position + 1.) * std::numbers::pi / 4.;
    pan[0] *= std::numbers::sqrt2 * std::cos(angle); pan[1] *= std::numbers::sqrt2 * std::sin(angle);
  } else pan = audio_stereo_balance(pan, position);
  for (std::size_t c = 0; c < input.size(); ++c) {
    const auto tremolo = input[c] * (1. - depth * .5 * (1. - lfo[c]));
    input[c] = s.pan == 0. ? tremolo : s.pan == 1. ? pan[c] : std::lerp(tremolo, pan[c], s.pan);
  }
  return input;
}
} // namespace vecto::core
