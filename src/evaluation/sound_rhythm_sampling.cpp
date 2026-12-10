#include "vecto/core/sound_rhythm_sampling.hpp"
#include "scalar_noise_evaluator.hpp"
#include <algorithm>
#include <limits>

namespace vecto::core {
double SoundRhythmSchedule::time(std::int64_t event) const {
  return (event / count) * period + times[event % count];
}
std::int64_t SoundRhythmSchedule::last(double beat) const {
  const auto cycle = static_cast<std::int64_t>(std::floor(beat / period));
  const auto end = std::upper_bound(times.begin(), times.begin() + count, beat - cycle * period);
  return cycle * count + (end - times.begin()) - 1;
}
SoundRhythmSchedule sound_rhythm_schedule(const SoundRhythmIntent& rhythm) {
  SoundRhythmSchedule result;
  const auto& p = rhythm.pattern;
  const auto steps = p.mode == SoundPatternMode::regular ? 1 : p.steps;
  result.slots = steps % 2 ? steps * 2 : steps;
  const auto interval = rhythm.every * (rhythm.unit == SoundRhythmUnit::bars ? rhythm.beats_per_bar : 1);
  result.period = result.slots * interval;
  const auto pulses = std::min(p.pulses, steps);
  for (std::int64_t i = 0; i < result.slots; ++i) {
    const auto slot = (i + steps - p.rotation % steps) % steps;
    const double accent = p.mode == SoundPatternMode::regular ? 1.0 : p.accents[slot];
    if (accent <= 0 || (p.mode == SoundPatternMode::euclidean && (slot * pulses) % steps >= pulses)) continue;
    result.times[result.count] = (i + (i % 2 ? p.swing : 0)) * interval;
    result.steps[result.count] = i;
    result.accents[result.count++] = accent;
  }
  return result;
}
namespace {
double seeded_random(std::int64_t seed, std::uint64_t step) {
  // Same integer avalanche as generated-member randomness, keyed by event identity.
  auto hash = static_cast<std::uint32_t>(seed) ^ static_cast<std::uint32_t>(step) * 0x9e3779b1u ^
      static_cast<std::uint32_t>(step >> 32) * 0x85ebca6bu;
  hash = (hash ^ (hash >> 16)) * 0x21f0aaadu;
  hash = (hash ^ (hash >> 15)) * 0x735a2d97u;
  return double(hash ^ (hash >> 15)) / 4294967296.0;
}
double event_random(const SoundPatternIntent& pattern, std::uint64_t step) {
  return seeded_random(pattern.seed, step);
}
}
double sound_rhythm_influence(const SoundRhythmIntent& rhythm, std::span<const SoundBeatMarker> beats,
    const std::vector<SplineProfilePoint>& envelope, double seconds, std::uint32_t member,
    const SoundRhythmSchedule* prepared) {
  const double interval = rhythm.every * (rhythm.unit == SoundRhythmUnit::bars ? rhythm.beats_per_bar : 1);
  const double delay = rhythm.item_timing == SoundItemTiming::wave ? member * rhythm.member_delay_beats :
      rhythm.item_timing == SoundItemTiming::random ? seeded_random(rhythm.item_seed, member) * interval : 0.0;
  double beat = (rhythm.timing == SoundRhythmTiming::beat_map ? sound_map_beat_at(beats, seconds) :
      seconds * rhythm.bpm / 60.0) - rhythm.offset_beats - delay;
  if (!std::isfinite(beat) || beat < 0) return 0;
  double structure = 1;
  const auto scope = rhythm.structure.scope;
  if (scope != SoundRhythmScope::events) {
    double phase{}, gain = 1;
    if (scope == SoundRhythmScope::phrase || scope == SoundRhythmScope::phrase_pattern) {
      const auto length = rhythm.structure.phrase_bars * rhythm.beats_per_bar;
      phase = std::fmod(beat, length) / length;
    } else {
      const SoundSectionIntent* active{};
      for (const auto& section : rhythm.structure.sections)
        if (section.enabled && beat >= section.start && beat < section.end) active = &section;
      if (!active) return 0;
      phase = (beat - active->start) / (active->end - active->start); gain = active->gain;
    }
    structure = std::clamp(gain * evaluate_spline_profile(envelope, phase).value_or(0), 0.0, 1.0);
    if (scope == SoundRhythmScope::phrase || scope == SoundRhythmScope::sections) return structure;
  }
  if (beat / interval > 1e15) return 0;
  const double epsilon = std::min(interval * 1e-9, 16 * std::numeric_limits<double>::epsilon() * std::max(1.0, beat));
  beat += epsilon;
  const auto& p = rhythm.pattern;
  if (p.mode == SoundPatternMode::regular && p.swing == 0 && p.random == SoundRandomMode::off &&
      (p.retrigger == SoundRetrigger::restart || rhythm.mode == SoundRhythmMode::cycle)) {
    const auto elapsed = std::fmod(beat, interval);
    const auto length = rhythm.mode == SoundRhythmMode::cycle ? interval : rhythm.duration_beats;
    return elapsed >= length ? 0 : structure * std::clamp(evaluate_spline_profile(envelope, elapsed / length).value_or(0), 0.0, 1.0);
  }
  const auto local = prepared ? SoundRhythmSchedule{} : sound_rhythm_schedule(rhythm);
  const auto& grid = prepared ? *prepared : local;
  if (!grid.count) return 0;
  auto event = grid.last(beat);
  if (event < 0) return 0;
  if (rhythm.mode == SoundRhythmMode::spike && p.retrigger == SoundRetrigger::ignore) {
    // The accepted trigger phases form a finite-state periodic walk. Skip its
    // repeated cycle; never replay unbounded playback history during a seek.
    std::array<std::int64_t, 32> seen; seen.fill(-1);
    std::int64_t accepted{}; bool jumped{};
    for (std::size_t n = 0; n < 66; ++n) {
      const auto phase = accepted % grid.count;
      if (!jumped && seen[phase] >= 0) {
        const auto stride = accepted - seen[phase];
        const auto span = grid.time(accepted) - grid.time(seen[phase]);
        accepted += static_cast<std::int64_t>(std::floor((beat - grid.time(accepted)) / span)) * stride;
        jumped = true;
      }
      seen[phase] = accepted;
      const auto next = grid.last(grid.time(accepted) + rhythm.duration_beats - epsilon) + 1;
      if (next > event) break;
      accepted = std::max(accepted + 1, next);
    }
    event = accepted;
  }
  const auto random = [&](std::int64_t index) {
    const auto step = index / grid.count * grid.slots + grid.steps[index % grid.count];
    return event_random(p, static_cast<std::uint64_t>(step));
  };
  double total{};
  const int voices = rhythm.mode == SoundRhythmMode::spike && p.retrigger == SoundRetrigger::add ? 64 : 1;
  for (int voice = 0; voice < voices && event >= 0; ++voice, --event) {
    const auto start = grid.time(event), next = grid.time(event + 1);
    const auto length = rhythm.mode == SoundRhythmMode::cycle ? next - start : rhythm.duration_beats;
    const auto elapsed = beat - start;
    if (elapsed >= length) break;
    double strength = grid.accents[event % grid.count];
    if (p.random != SoundRandomMode::off) {
      double value = random(event);
      if (p.random == SoundRandomMode::blend) {
        const auto t = std::clamp(elapsed / (next - start), 0.0, 1.0);
        value = std::lerp(value, random(event + 1), t * t * (3 - 2 * t));
      }
      strength *= std::lerp(1.0, value, p.random_amount);
    }
    total += strength * std::clamp(evaluate_spline_profile(envelope, elapsed / length).value_or(0), 0.0, 1.0);
    if (total >= 1) return structure;
  }
  return total * structure;
}
} // namespace vecto::core
