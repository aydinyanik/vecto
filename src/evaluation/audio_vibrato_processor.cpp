#include "audio_vibrato_processor.hpp"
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
double amplitude(double cents, double hz, AudioTremoloShape shape) noexcept {
  // y(t)=x(t-D(t)): pitch ratio = 1-D'(t). Calibrate the larger (downward)
  // cents excursion exactly, rather than over-pitching at large Depth.
  const auto speed = -std::expm1(-cents * std::numbers::ln2 / 1200.);
  return speed / ((shape == AudioTremoloShape::sine ? 2. * std::numbers::pi : 4.) * std::max(.1, hz));
}
double clock_hz(const AudioVibratoRamp& r, const AudioVibratoParameters& p, double free_hz) noexcept {
  return p.sync && r.clock_valid ? (r.beat_to - r.beat_from) /
      (r.seconds * kAudioDelayDivisionBeats[std::size_t(p.division)]) : free_hz;
}
}
AudioVibratoRamp audio_vibrato_ramp(const AudioEffect& e, const AudioVibratoControl& c,
    double frame, double step, std::uint32_t rate, AudioProbeSampler* probe, AudioWahPhase* cache,
    std::stop_token stop, bool integrate) {
  const auto specs = audio_fx_numbers(e.kind);
  const auto number = [&](std::size_t n, double at) {
    auto v = sample(c.numbers[n], at, e.vibrato.*kAudioVibratoMembers[n]);
    if (probe && !e.fields.empty()) v = probe->value(e.id, specs[n].member, v, e.filter_mode, at);
    return std::clamp(v, specs[n].minimum, specs[n].maximum);
  };
  const auto at = [&](double time) {
    auto p = e.vibrato;
    for (std::size_t n = 0; n < kAudioVibratoMembers.size(); ++n) p.*kAudioVibratoMembers[n] = number(n, time);
    p.shape = static_cast<AudioTremoloShape>(sample(c.shape, time, static_cast<std::int64_t>(p.shape)));
    p.sync = sample(c.sync, time, p.sync);
    p.division = static_cast<AudioDelayDivision>(sample(c.division, time, static_cast<std::int64_t>(p.division)));
    return p;
  };
  AudioVibratoRamp r; r.from = at(frame); r.to = at(frame + step); r.rate = rate;
  r.seconds = double(kAudioControlFrames) / rate;
  if (r.from.sync || r.to.sync) {
    const auto a = audio_delay_beat_position(c.clock, frame), b = audio_delay_beat_position(c.clock, frame + step);
    if (a && b) { r.beat_from = *a; r.beat_to = *b; r.clock_valid = true; }
  }
  if (!integrate) return r;
  const auto block = std::max<std::int64_t>(0, std::llround((frame - c.start_frame) / step));
  const bool driven = c.numbers[0] || (probe && std::ranges::any_of(e.fields, [](const auto& f) {
    return f.target_properties.empty() || std::ranges::find(f.target_properties, "vibrato.rate") != f.target_properties.end();
  }));
  r.phase = driven ? audio_lfo_phase(block, c.start_frame, step, rate,
      [&](double time) { return number(0, time); }, cache, stop) : std::fmod(double(block) * r.seconds * e.vibrato.rate, 1.);
  return r;
}
double audio_vibrato_history(const AudioVibratoRamp& r) noexcept {
  const auto depth = std::max(r.from.depth, r.to.depth);
  if (depth == 0.) return 0.;
  const auto free_hz = std::min(r.from.rate, r.to.rate);
  double result{};
  for (const auto& p : {r.from, r.to})
    result = std::max(result, 2. * amplitude(depth, clock_hz(r, p, free_hz), p.shape));
  return result + 3. / r.rate;
}
void AudioVibratoState::prepare(std::uint32_t rate) {
  delay.line.resize(static_cast<std::size_t>(std::ceil(rate * kAudioVibratoMaxDelaySeconds)) + 4);
}
void AudioVibratoState::reset() noexcept { std::ranges::fill(delay.line, std::array<double, 2>{}); delay.write = 0; }
std::size_t AudioVibratoState::bytes() const noexcept { return delay.line.capacity() * sizeof(delay.line.front()); }
std::array<double, 2> process_audio_vibrato(const AudioVibratoRamp& r, std::array<double, 2> input,
    double t, AudioVibratoState& s) noexcept {
  auto& b = s.delay;
  if (b.line.empty()) return input;
  b.line[b.write] = input; // Current sample permits a true zero-delay identity.
  const auto depth = std::lerp(r.from.depth, r.to.depth, t), hz = std::lerp(r.from.rate, r.to.rate, t);
  const auto stereo = std::lerp(r.from.stereo_phase, r.to.stereo_phase, t) / 360.;
  const auto free_phase = r.phase + r.seconds * (r.from.rate * t + .5 * (r.to.rate - r.from.rate) * t * t);
  const auto trajectory = [&](const AudioVibratoParameters& p, unsigned c) {
    auto phase = p.sync && r.clock_valid ? std::lerp(r.beat_from, r.beat_to, t) /
        kAudioDelayDivisionBeats[std::size_t(p.division)] : free_phase;
    phase += c * stereo; phase -= std::floor(phase);
    const auto wave = p.shape == AudioTremoloShape::sine ? std::sin(2. * std::numbers::pi * phase) :
        1. - 4. * std::abs(phase - .5);
    const auto a = amplitude(depth, clock_hz(r, p, hz), p.shape);
    // One sample is the minimal full cubic guard. Fade that guard away below
    // one cent, so keyed Depth zero has no residual latency or bypass switch.
    return a * (1. + wave) * r.rate + std::min(1., depth);
  };
  if (depth != 0.) for (unsigned c = 0; c < 2; ++c) {
    // Step shape/clock changes interpolate the read position on the absolute
    // control grid. No free-running phase, IIR smoother, or hidden wet/dry mix.
    const auto delay = std::lerp(trajectory(r.from, c), trajectory(r.to, c), t);
    input[c] = b.read(std::clamp(delay, 0., double(b.line.size() - 3)), c);
  }
  b.write = (b.write + 1) % b.line.size();
  return input;
}
}
