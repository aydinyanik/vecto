#include "audio_chorus_processor.hpp"
#include "audio_probe_sampler.hpp"
#include "audio_wah_processor.hpp"
#include "vecto/core/animation.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace vecto::core {
namespace {
template<class T> T sample(const AnimationTrack* track, double frame, T base) {
  if (track) if (const auto value = sample_track(*track, frame))
    if (const auto* typed = std::get_if<T>(&*value)) return *typed;
  return base;
}
std::pair<double, double> centre_depth(const AudioChorusParameters& p) noexcept {
  const bool flanger = p.mode == AudioChorusMode::flanger;
  const auto low = flanger ? .5 : 5., high = flanger ? 10. : 40.;
  const auto centre = std::clamp(p.delay, low, high);
  return {.001 * centre, .00001 * p.depth * std::min(centre - low, high - centre)};
}
}
AudioChorusRamp audio_chorus_ramp(const AudioEffect& e, const AudioChorusControl& c, double frame,
    double step, std::uint32_t rate, AudioProbeSampler* probe, AudioWahPhase* cache, std::stop_token stop, bool integrate) {
  const auto specs = audio_fx_numbers(AudioEffectKind::chorus);
  const auto number = [&](std::size_t n, double at) {
    auto value = sample(c.numbers[n], at, e.chorus.*kAudioChorusMembers[n]);
    if (probe && !e.fields.empty()) value = probe->value(e.id, specs[n].member, value, e.filter_mode, at);
    return std::clamp(value, specs[n].minimum, specs[n].maximum);
  };
  const auto at = [&](double time) {
    auto p = e.chorus;
    p.mode = static_cast<AudioChorusMode>(sample(c.mode, time, static_cast<std::int64_t>(p.mode)));
    p.voices = sample(c.voices, time, p.voices);
    if (probe && !e.fields.empty()) p.voices = std::clamp<std::int64_t>(std::llround(
        probe->value(e.id, "chorus.voices", double(p.voices), e.filter_mode, time)), 1, 4);
    for (std::size_t n = 0; n < kAudioChorusMembers.size(); ++n) p.*kAudioChorusMembers[n] = number(n, time);
    return p;
  };
  AudioChorusRamp result{at(frame), at(frame + step), 0., rate};
  if (!integrate) return result;
  const auto block = std::max<std::int64_t>(0, std::llround((frame - c.start_frame) / step));
  const auto seconds = double(kAudioControlFrames) / rate;
  const bool driven = c.numbers[0] || (probe && std::ranges::any_of(e.fields, [](const auto& f) {
    return f.target_properties.empty() || std::ranges::find(f.target_properties, "chorus.rate") != f.target_properties.end();
  }));
  if (!driven) { result.phase = std::fmod(double(block) * seconds * e.chorus.rate, 1.); return result; }
  if (cache && cache->rate != rate) { cache->blocks.clear(); cache->rate = rate; }
  std::int64_t begin{}; double phase{};
  if (cache) {
    auto it = cache->blocks.upper_bound(block);
    if (it != cache->blocks.begin()) { --it; begin = it->first; phase = it->second; }
  }
  auto a = number(0, c.start_frame + double(begin) * step);
  for (auto b = begin; b < block; ++b) {
    if ((b % 1024) == 0 && stop.stop_requested()) throw std::runtime_error("Chorus phase preparation cancelled");
    const auto next = number(0, c.start_frame + double(b + 1) * step);
    phase = std::fmod(phase + .5 * (a + next) * seconds, 1.); a = next;
    if (cache && ((b + 1) % 1024 == 0)) cache->blocks[b + 1] = phase;
    if (cache && cache->blocks.size() > 128) cache->blocks.erase(cache->blocks.begin());
  }
  result.phase = phase;
  if (cache) {
    cache->blocks[block] = phase;
    if (cache->blocks.size() > 128) cache->blocks.erase(cache->blocks.begin());
  }
  return result;
}
double audio_chorus_delay(const AudioChorusParameters& p, double phase, unsigned voice, unsigned channel) noexcept {
  const auto [centre, depth] = centre_depth(p);
  const auto voices = p.mode == AudioChorusMode::flanger ? 1. : double(p.voices);
  return centre + depth * std::sin(2. * std::numbers::pi * (phase + double(voice) / voices + channel * p.spread / 360.));
}
double audio_chorus_longest(const AudioChorusParameters& p) noexcept {
  const auto [centre, depth] = centre_depth(p); return centre + depth;
}
double audio_chorus_tail(double seconds, double feedback, std::uint32_t rate) noexcept {
  const auto f = std::clamp(std::abs(feedback) * .01, 0., .95);
  const auto repeats = f == 0. ? 1. : 1. + std::ceil(std::log(kAudioTailFloor * (1. - f)) / std::log(f));
  // Two older neighbours participate in cubic reads. The bounded-input sum
  // covers an arbitrary prior signal, including signed feedback, not just impulses.
  return std::min(kAudioChorusMaxTailSeconds, repeats * (seconds + 2. / rate));
}
void AudioChorusState::prepare(std::uint32_t rate) {
  for (unsigned i = 0; i < banks.size(); ++i) banks[i].line.resize(static_cast<std::size_t>(std::ceil(rate * (i == 4 ? .010 : .040))) + 4);
}
void AudioChorusState::reset() noexcept {
  for (auto& b : banks) { std::ranges::fill(b.line, std::array<double, 2>{}); b.write = 0; }
  initialized = false; fade_remaining = 0; weights = {}; fade_from = {};
}
std::size_t AudioChorusState::bytes() const noexcept {
  std::size_t result{};
  for (const auto& b : banks) result += b.line.capacity() * sizeof(b.line.front());
  return result;
}
std::array<double, 2> process_audio_chorus(const AudioChorusRamp& r, std::array<double, 2> input,
    double t, double smoothing, AudioChorusState& s) noexcept {
  const auto selected = r.from.mode == AudioChorusMode::flanger ? 4u : static_cast<unsigned>(r.from.voices - 1);
  if (!s.initialized) {
    s.smooth = r.from; s.selected = selected; s.weights[selected] = 1.; s.initialized = true;
  }
  if (s.selected != selected) {
    s.selected = selected; s.fade_from = s.weights; s.fade_remaining = kAudioControlFrames;
  }
  if (s.fade_remaining) {
    const auto blend = double(kAudioControlFrames - s.fade_remaining + 1) / kAudioControlFrames;
    for (unsigned i = 0; i < s.weights.size(); ++i) s.weights[i] = std::lerp(s.fade_from[i], i == selected ? 1. : 0., blend);
    --s.fade_remaining;
  }
  // Rate uses the absolute integral rather than a history-dependent smoother.
  for (std::size_t n = 1; n < kAudioChorusMembers.size(); ++n) {
    const auto m = kAudioChorusMembers[n];
    s.smooth.*m += smoothing * (std::lerp(r.from.*m, r.to.*m, t) - s.smooth.*m);
  }
  const auto phase = r.phase + double(kAudioControlFrames) / r.rate *
      (r.from.rate * t + .5 * (r.to.rate - r.from.rate) * t * t);
  std::array<double, 2> wet{};
  for (unsigned i = 0; i < s.banks.size(); ++i) {
    auto& b = s.banks[i];
    if (b.line.empty()) continue; // Allocation belongs to worker preparation.
    auto p = s.smooth; p.mode = i == 4 ? AudioChorusMode::flanger : AudioChorusMode::chorus;
    p.voices = i == 4 ? 1 : i + 1;
    for (unsigned c = 0; c < 2; ++c) {
      double delayed{};
      for (unsigned v = 0; v < static_cast<unsigned>(p.voices); ++v)
        delayed += b.read(std::clamp(audio_chorus_delay(p, phase, v, c) * r.rate, 2., double(b.line.size() - 3)), c);
      delayed /= double(p.voices);
      b.line[b.write][c] = input[c] + .01 * p.feedback * delayed;
      wet[c] += s.weights[i] * delayed;
    }
    b.write = (b.write + 1) % b.line.size();
  }
  if (r.from.mix == 0. && r.to.mix == 0.) return input;
  for (unsigned c = 0; c < 2; ++c) input[c] = std::lerp(input[c], wet[c], .01 * s.smooth.mix);
  return input;
}
} // namespace vecto::core
