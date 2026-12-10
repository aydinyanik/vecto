#include "audio_delay_processor.hpp"
#include "audio_probe_curve.hpp"
#include "audio_probe_sampler.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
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
std::span<const SoundBeatMarker> markers_at(const AudioDelayControl& c, double frame, std::vector<SoundBeatMarker>& storage) {
  const auto& markers = c.clock->sound->sound_beats;
  if (!std::ranges::any_of(c.beat_times, [](const auto* track) { return track != nullptr; })) return markers;
  storage = markers;
  for (std::size_t i = 0; i < c.beat_times.size(); ++i) storage[i].time = sample(c.beat_times[i], frame, storage[i].time);
  bound_sampled_sound_beats(storage);
  return storage;
}
double duration(const AudioDelayControl& c, const AudioDelayParameters& p, double frame) {
  if (!p.sync || !c.clock) return p.time * .001;
  const auto beats = kAudioDelayDivisionBeats[std::size_t(p.division)];
  if (const auto* sound = c.clock->sound) {
    const auto timing = sample(c.timing, frame, static_cast<std::int64_t>(sound->sound.timing));
    if (timing == static_cast<std::int64_t>(SoundRhythmTiming::bpm))
      return beats * 60. / std::clamp(sample(c.tempo, frame, sound->sound.bpm), 1., 999.);
    std::vector<SoundBeatMarker> sampled_markers;
    const auto markers = markers_at(c, frame, sampled_markers);
    if (markers.size() < 2) return p.time * .001;
    const auto phase = sound_map_beat_at(markers, frame / c.fps);
    const auto seconds = frame / c.fps - sound_map_time_at(markers, phase - beats);
    if (std::isfinite(seconds) && seconds > 0.) return seconds;
  } else {
    const auto phase = c.clock->beats(frame / c.fps, AudioProbeLapsPer::beat);
    const auto seconds = frame / c.fps - c.clock->seconds(phase - beats, AudioProbeLapsPer::beat);
    if (std::isfinite(seconds) && seconds > 0.) return seconds;
  }
  return p.time * .001; // Same missing-beat-data fallback as the probe: no invented tempo.
}
}
void compile_audio_delay_clock(AudioDelayControl& c, const Document& d, const Uuid& owner) {
  const auto probes = audio_probes(d, owner);
  const auto source = probes.empty() ? owner : probes.front().beat_source.value_or(owner);
  auto clock = std::make_shared<AudioProbeCurve>(); clock->prepare_beats(d, source);
  if (const auto* board = d.owning_artboard(owner)) c.fps = board->timeline.fps;
  const auto get = [&](std::string_view property) {
    const auto* track = d.find_raw_only_animation_track(source, property);
    return track && track->enabled ? track : nullptr;
  };
  if (clock->sound) {
    c.tempo = get("effector.sound.bpm"); c.timing = get("effector.sound.timing"); c.offset = get("effector.sound.offset");
    c.capacity_seconds = std::max(2., 360. / (c.tempo ? 1. : clock->sound->sound.bpm));
    for (const auto& marker : clock->sound->sound_beats) c.beat_times.push_back(get(sound_beat_property(marker.id)));
  }
  const auto& markers = clock->sound ? clock->sound->sound_beats : clock->clip_beats;
  const auto bound = [&](std::size_t i, bool high) {
    auto value = markers[i].time;
    if (i < c.beat_times.size() && c.beat_times[i]) for (const auto& key : c.beat_times[i]->keys)
      if (const auto* number = std::get_if<double>(&key.value)) value = high ? std::max(value, *number) : std::min(value, *number);
    return value;
  };
  for (std::size_t i = 1; i < markers.size(); ++i)
    c.capacity_seconds = std::max(c.capacity_seconds, 6. * (bound(i, true) - bound(i - 1, false)));
  c.variable_clock = c.tempo || c.timing || !markers.empty();
  c.clock = std::move(clock);
}
std::optional<double> audio_delay_beat_position(const AudioDelayControl& c, double frame) {
  if (!c.clock) return {};
  if (const auto* sound = c.clock->sound) {
    const auto offset = sample(c.offset, frame, sound->sound.offset_beats);
    const auto timing = sample(c.timing, frame, static_cast<std::int64_t>(sound->sound.timing));
    if (timing == static_cast<std::int64_t>(SoundRhythmTiming::bpm))
      return frame / c.fps * std::clamp(sample(c.tempo, frame, sound->sound.bpm), 1., 999.) / 60. - offset;
    std::vector<SoundBeatMarker> storage;
    const auto markers = markers_at(c, frame, storage);
    if (markers.size() >= 2) return sound_map_beat_at(markers, frame / c.fps) - offset;
  } else if (c.clock->clip_beats.size() >= 2) return c.clock->beats(frame / c.fps, AudioProbeLapsPer::beat);
  return {};
}
AudioDelayRamp audio_delay_ramp(const AudioEffect& e, const AudioDelayControl& c,
    double frame, double step, std::uint32_t rate, AudioProbeSampler* probe) {
  AudioDelayRamp r; r.rate = rate;
  const auto specs = audio_fx_numbers(AudioEffectKind::delay);
  const auto at = [&](double time) {
    auto p = e.delay;
    for (std::size_t n = 0; n < kAudioDelayMembers.size(); ++n) {
      auto value = sample(c.numbers[n], time, p.*kAudioDelayMembers[n]);
      if (probe && !e.fields.empty()) value = probe->value(e.id, specs[n].member, value, e.filter_mode, time);
      p.*kAudioDelayMembers[n] = std::clamp(value, specs[n].minimum, specs[n].maximum);
    }
    p.sync = sample(c.sync, time, p.sync); p.ping_pong = sample(c.ping_pong, time, p.ping_pong);
    p.division = static_cast<AudioDelayDivision>(sample(c.division, time, static_cast<std::int64_t>(p.division)));
    return p;
  };
  r.from = at(frame); r.to = at(frame + step);
  r.seconds_from = duration(c, r.from, frame);
  // Discrete controls take effect at their control boundary, never in advance.
  auto next = r.to; next.sync = r.from.sync; next.division = r.from.division;
  r.seconds_to = duration(c, next, frame + step);
  return r;
}
void AudioDelayState::prepare(double seconds, std::uint32_t rate) {
  const auto size = std::ceil(seconds * rate) + 2.;
  if (!std::isfinite(size) || size * sizeof(line.front()) > 512. * 1024. * 1024.)
    throw std::runtime_error("Delay history exceeds its 512 MiB per-effect budget");
  if (size <= double(line.size())) return;
  std::vector<std::array<double, 2>> grown(static_cast<std::size_t>(size));
  for (std::size_t age = 1; age <= line.size(); ++age)
    grown[grown.size() - age] = line[(write + line.size() - age) % line.size()];
  line = std::move(grown); write = 0;
}
void AudioDelayState::reset() noexcept {
  std::ranges::fill(line, std::array<double, 2>{}); write = 0; low = {};
  initialized = false;
}
std::array<double, 2> process_audio_delay(const AudioDelayRamp& r, std::array<double, 2> input,
    double t, double smoothing, AudioDelayState& s) noexcept {
  const auto target = std::max(1., std::lerp(r.seconds_from, r.seconds_to, t) * r.rate);
  if (!s.initialized) {
    s.samples = target; s.feedback = r.from.feedback; s.high_cut = r.from.high_cut;
    s.mix = r.from.mix; s.ping = r.from.ping_pong ? 1. : 0.; s.initialized = true;
  }
  // Linear fractional read, continuously moving tape head; bounded speed avoids
  // teleporting the read pointer even for Step keys or Sync/Division switches.
  s.samples += std::clamp(smoothing * (target - s.samples), -kAudioDelaySlew, kAudioDelaySlew);
  s.feedback = std::lerp(s.feedback, std::lerp(r.from.feedback, r.to.feedback, t), smoothing);
  s.high_cut = std::lerp(s.high_cut, std::lerp(r.from.high_cut, r.to.high_cut, t), smoothing);
  s.mix = std::lerp(s.mix, std::lerp(r.from.mix, r.to.mix, t), smoothing);
  s.ping += std::clamp((r.from.ping_pong ? 1. : 0.) - s.ping, -1./32., 1./32.);
  const auto delay = std::clamp(s.samples, 1., double(s.line.size() - 2));
  const auto age = static_cast<std::size_t>(delay), next = age + 1;
  const auto& a = s.line[(s.write + s.line.size() - age) % s.line.size()];
  const auto& b = s.line[(s.write + s.line.size() - next) % s.line.size()];
  std::array<double, 2> wet;
  const auto alpha = -std::expm1(-2. * std::numbers::pi * std::min(s.high_cut, .45 * r.rate) / r.rate);
  for (std::size_t c = 0; c < 2; ++c) {
    wet[c] = std::lerp(a[c], b[c], delay - double(age));
    s.low[c] = std::lerp(s.low[c], wet[c], alpha);
  }
  for (std::size_t c = 0; c < 2; ++c)
    s.line[s.write][c] = input[c] + .01 * s.feedback * std::lerp(s.low[c], s.low[1 - c], s.ping);
  s.write = (s.write + 1) % s.line.size();
  if (r.from.mix == 0. && r.to.mix == 0.) return input;
  for (std::size_t c = 0; c < 2; ++c) input[c] = std::lerp(input[c], wet[c], .01 * s.mix);
  return input;
}
} // namespace vecto::core
