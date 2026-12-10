#include "audio_phaser_processor.hpp"
#include "audio_probe_sampler.hpp"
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
double coefficient(double hz, std::uint32_t rate) noexcept {
  return std::tan(std::numbers::pi * std::min(hz, .45 * rate) / rate);
}
}
AudioPhaserRamp audio_phaser_ramp(const AudioEffect& e, const AudioPhaserControl& c,
    double frame, double step, std::uint32_t rate, AudioProbeSampler* probe, AudioWahPhase* cache,
    std::stop_token stop, bool integrate) {
  const auto specs = audio_fx_numbers(e.kind);
  const auto number = [&](std::size_t n, double at) {
    auto v = sample(c.numbers[n], at, e.phaser.*kAudioPhaserMembers[n]);
    if (probe && !e.fields.empty()) v = probe->value(e.id, specs[n].member, v, e.filter_mode, at);
    return std::clamp(v, specs[n].minimum, specs[n].maximum);
  };
  const auto at = [&](double time) {
    auto p = e.phaser;
    for (std::size_t n = 0; n < kAudioPhaserMembers.size(); ++n) p.*kAudioPhaserMembers[n] = number(n, time);
    p.stages = static_cast<AudioPhaserStages>(sample(c.stages, time, static_cast<std::int64_t>(p.stages)));
    p.sync = sample(c.sync, time, p.sync);
    p.division = static_cast<AudioDelayDivision>(sample(c.division, time, static_cast<std::int64_t>(p.division)));
    return p;
  };
  AudioPhaserRamp r; r.from = at(frame); r.to = at(frame + step); r.rate = rate;
  if (!integrate) return r;
  if (r.from.sync) {
    const auto a = audio_delay_beat_position(c.clock, frame), b = audio_delay_beat_position(c.clock, frame + step);
    if (a && b) { r.beat_from = *a; r.beat_to = *b; r.synced = true; }
  }
  const auto block = std::max<std::int64_t>(0, std::llround((frame - c.start_frame) / step));
  const bool driven = c.numbers[0] || (probe && std::ranges::any_of(e.fields, [](const auto& f) {
    return f.target_properties.empty() || std::ranges::find(f.target_properties, "phaser.rate") != f.target_properties.end();
  }));
  r.phase = driven ? audio_lfo_phase(block, c.start_frame, step, rate,
      [&](double time) { return number(0, time); }, cache, stop) :
      std::fmod(double(block) * kAudioControlFrames / rate * e.phaser.rate, 1.);
  return r;
}
double audio_phaser_tail(double low, double high, double feedback, std::uint32_t rate) noexcept {
  const auto f = std::clamp(std::abs(feedback) * .01, 0., .95);
  // Closed-loop analogue poles: (1+s)^N = f*(1-s)^N. Include the
  // slowest of ALL warm banks (N=12), either feedback sign and both frequency
  // limits, including the high-frequency bilinear pole approaching -1.
  const auto root = std::pow(f, 1. / 12.);
  const auto h = (1. - root) / (1. + root);
  const auto a = coefficient(low, rate), b = coefficient(high, rate);
  const auto decay = 2. * rate * h * std::min({a, b, 1. / a, 1. / b});
  // 64 decay constants cover the repeated-pole settling at f=0 and cascade
  // transients; -log(1-f) includes accumulation of arbitrary bounded input,
  // rather than an isolated impulse. The legal worst case is below 256 s.
  return std::min(kAudioPhaserMaxTailSeconds, .032 + (64. - std::log1p(-f)) / decay);
}
std::array<double, 2> process_audio_phaser(const AudioPhaserRamp& r, std::array<double, 2> input,
    double t, double smoothing, AudioPhaserState& s) noexcept {
  const auto& p = r.from;
  const bool first = !s.initialized;
  if (first) { s.smooth = p; s.weights[std::size_t(p.stages)] = 1.; s.synced = r.synced; s.initialized = true; }
  if (s.smooth.stages != p.stages) {
    s.fade_from = s.weights; s.stage_remaining = kAudioControlFrames; s.smooth.stages = p.stages;
  }
  if (s.stage_remaining) {
    const auto blend = double(kAudioControlFrames - --s.stage_remaining) / kAudioControlFrames;
    for (std::size_t i = 0; i < s.weights.size(); ++i)
      s.weights[i] = std::lerp(s.fade_from[i], i == std::size_t(p.stages) ? 1. : 0., blend);
  }
  if (s.synced != r.synced || (r.synced && s.smooth.division != p.division)) {
    s.clock_from = s.last_lfo; s.clock_remaining = kAudioControlFrames;
    s.synced = r.synced; s.smooth.division = p.division;
  }
  // Rate belongs to the shared absolute integral; smoothing it would make phase
  // depend on a seek's history. Low/High smooth in the positive TPT domain below.
  for (const auto m : {&AudioPhaserParameters::depth, &AudioPhaserParameters::feedback,
      &AudioPhaserParameters::stereo_phase, &AudioPhaserParameters::mix})
    s.smooth.*m += smoothing * (std::lerp(p.*m, r.to.*m, t) - s.smooth.*m);
  const auto seconds = double(kAudioControlFrames) / r.rate;
  const auto phase = r.synced ? std::lerp(r.beat_from, r.beat_to, t) / kAudioDelayDivisionBeats[std::size_t(p.division)] :
      r.phase + seconds * (p.rate * t + .5 * (r.to.rate - p.rate) * t * t);
  auto low = std::lerp(p.low_frequency, r.to.low_frequency, t), high = std::lerp(p.high_frequency, r.to.high_frequency, t);
  if (low > high) std::swap(low, high);
  const auto clock_blend = s.clock_remaining ? double(kAudioControlFrames - --s.clock_remaining) / kAudioControlFrames : 1.;
  const auto feedback = .01 * s.smooth.feedback;
  std::array<double, 2> wet{};
  for (unsigned c = 0; c < 2; ++c) {
    auto lfo = std::sin(2. * std::numbers::pi * (phase + c * s.smooth.stereo_phase / 360.));
    lfo = std::lerp(s.clock_from[c], lfo, clock_blend); s.last_lfo[c] = lfo;
    const auto hz = std::exp(std::lerp(std::log(low), std::log(high), .5 + .005 * s.smooth.depth * lfo));
    const auto target = coefficient(hz, r.rate);
    if (first) s.g[c] = target;
    s.g[c] += smoothing * (target - s.g[c]);
    // Energy-normalized TPT all-pass: an orthogonal scattering junction. Unlike
    // a direct-form coefficient swap this stays lossless under modulation.
    // For fixed g it is exactly (g - z)/(g + z), z=(1-z^-1)/(1+z^-1).
    const auto a = (s.g[c] - 1.) / (s.g[c] + 1.), b = 2. * std::sqrt(s.g[c]) / (1. + s.g[c]);
    for (std::size_t bank = 0; bank < s.banks.size(); ++bank) {
      const auto count = kAudioPhaserStageCounts[bank]; auto& states = s.banks[bank];
      double feedthrough{1.}, memory{};
      for (unsigned n = 0; n < count; ++n) { feedthrough *= a; memory = a * memory + b * states[n][c]; }
      // Solve the instantaneous feedback loop (ZDF), without a unit-delay
      // approximation. |f|<=.95 keeps this denominator strictly positive.
      const auto output = (feedthrough * input[c] + memory) / (1. - feedback * feedthrough);
      auto x = input[c] + feedback * output;
      for (unsigned n = 0; n < count; ++n) {
        const auto y = a * x + b * states[n][c];
        states[n][c] = b * x - a * states[n][c]; x = y;
      }
      wet[c] += s.weights[bank] * output;
    }
  }
  if (p.mix == 0. && r.to.mix == 0.) return input;
  for (unsigned c = 0; c < 2; ++c) input[c] = std::lerp(input[c], wet[c], .01 * s.smooth.mix);
  return input;
}
} // namespace vecto::core
