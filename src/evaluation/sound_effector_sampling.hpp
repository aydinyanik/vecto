#pragma once
#include "scalar_noise_evaluator.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/sound_rhythm_sampling.hpp"
#include "vecto/core/sound_signal_sampling.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core {

inline SoundSpectrumFrame sound_band_spectrum(const SoundAudioData& data, const SoundAudioIntent& audio,
                                             const SoundBandIntent& band, double seconds) {
  const double hop = double(data.hop_samples) / data.sample_rate;
  const double end = std::min(audio.trim_end, data.duration), length = end - audio.trim_start;
  const auto at = [&](double time) {
    if (audio.loop && length > 0) time = audio.trim_start + std::fmod(std::fmod(time - audio.trim_start, length) + length, length);
    return time < audio.trim_start || time >= end ? SoundSpectrumFrame{} : sound_spectrum_at(data, time, band.channel);
  };
  const auto signal = [&](double time) {
    auto current = at(time);
    if (band.response == SoundAudioResponse::transient) {
      const auto previous = at(time - hop);
      for (std::size_t i = 0; i < kSoundSpectrumCells; ++i) {
        const auto flux = std::max(0.0F, std::sqrt(current.power[i]) - std::sqrt(previous.power[i]));
        current.power[i] = flux * flux;
      }
    }
    return current;
  };
  const auto horizon = 8.0 * std::max(band.attack_seconds, band.release_seconds);
  if (horizon == 0.0) return signal(seconds);
  // Finite absolute-time reconstruction: at most 512 steps, independent of seek/playback history.
  const auto steps = std::clamp(static_cast<int>(std::ceil(horizon / hop)), 1, 512);
  const double step = horizon / steps;
  const auto attack = band.attack_seconds == 0.0 ? 0.0 : std::exp(-step / band.attack_seconds);
  const auto release = band.release_seconds == 0.0 ? 0.0 : std::exp(-step / band.release_seconds);
  SoundSpectrumFrame result;
  for (int sample = 0; sample <= steps; ++sample) {
    const auto input = signal(seconds - (steps - sample) * step);
    for (std::size_t i = 0; i < kSoundSpectrumCells; ++i) {
      const double old = std::sqrt(result.power[i]), next = std::sqrt(input.power[i]);
      const auto value = std::lerp(next, old, next > old ? attack : release);
      result.power[i] = static_cast<float>(value * value);
      result.peak[i] = static_cast<float>(std::lerp(double(input.peak[i]), double(result.peak[i]),
          input.peak[i] > result.peak[i] ? attack : release));
      if (input.peak_hz[i] > 0) result.peak_hz[i] = input.peak_hz[i];
    }
  }
  return result;
}

struct PreparedSoundBands final {
  SoundRhythmSchedule rhythm;
  static constexpr std::size_t resolution = 256;
  struct Band { bool active{}; SoundBandOutput output{}; std::array<double, resolution> values{}; };
  std::array<Band, 4> bands;
};
inline PreparedSoundBands prepare_sound_audio_influence(const SoundObjectIntent& effector, const SoundAudioResolver& resolve,
    double seconds, std::size_t members, std::optional<std::string>& warning, bool scalar = false) {
  PreparedSoundBands result;
  result.rhythm = sound_rhythm_schedule(effector.sound);
  if (effector.sound_signal == SoundSignal::rhythm || !effector.enabled) return result;
  const auto data = resolve ? resolve(effector.sound_audio.source) : nullptr;
  if (!data) { warning = "Sound WAV is unavailable; load, relink or update its audio source."; return result; }
  const auto time = sound_audio_time(*data, effector.sound_audio, seconds);
  if (!time) return result;
  const auto& audio = effector.sound_audio;
  bool solo{};
  for (std::size_t i = 0; i < result.bands.size(); ++i) {
    const auto& band = sound_audio_band(audio, i); solo |= band.enabled && band.solo;
  }
  for (std::size_t i = 0; i < result.bands.size(); ++i) {
    auto band = sound_audio_band(audio, i);
    if (!band.enabled || (solo && !band.solo)) continue;
    const double low = band.low_hz, high = std::min(band.high_hz, data->sample_rate * 0.5);
    if (low >= high) continue;
    auto& prepared = result.bands[i]; prepared.active = true; prepared.output = scalar ? SoundBandOutput::all : band.output;
    const auto spectrum = sound_band_spectrum(*data, audio, band, *time);
    const bool distributed = band.distribution != SoundBandDistribution::uniform && members > 1;
    const auto count = distributed ? PreparedSoundBands::resolution : 1;
    const auto width = std::lerp(1.0 / std::max<std::size_t>(1, members), 1.0, band.overlap);
    const auto frequency = [&](double fraction) {
      return band.distribution == SoundBandDistribution::logarithmic ?
          std::exp(std::lerp(std::log(std::max(1.0, low)), std::log(high), fraction)) : std::lerp(low, high, fraction);
    };
    for (std::size_t j = 0; j < count; ++j) {
      if (distributed) {
        const auto start = double(j) / (count - 1) * (1.0 - width);
        band.low_hz = frequency(start); band.high_hz = frequency(start + width);
      }
      auto level = sound_band_amplitude(*data, band, spectrum);
      if (band.normalize && band.response <= SoundAudioResponse::transient) {
        const auto channel = data->channels == 2 ? static_cast<std::size_t>(band.channel) : 0;
        const auto maximum = sound_band_amplitude(*data, band, data->reference[channel]);
        level = maximum > 1e-8 ? level / maximum : 0;
      }
      if (level < band.threshold) continue;
      const double influence = std::clamp((level - band.floor) * band.gain, 0.0, 1.0);
      auto mapped = std::clamp(evaluate_spline_profile(effector.sound_response, influence).value_or(influence), 0.0, 1.0);
      if (band.invert) mapped = 1 - mapped;
      prepared.values[j] = std::lerp(band.output_low, band.output_high, mapped);
    }
    if (!distributed) prepared.values.fill(prepared.values[0]);
  }
  return result;
}

// Absolute timeline sampling: no playback history, accumulated phase or audio IO.
inline double sound_effector_influence(const SoundObjectIntent& effector,
                                      double seconds, std::uint32_t member, const SoundRhythmSchedule* schedule = nullptr,
                                      bool scalar = false) {
  if (!scalar) return sound_rhythm_influence(effector.sound, effector.sound_beats, effector.sound_envelope, seconds, member, schedule);
  auto rhythm = effector.sound;
  rhythm.item_timing = SoundItemTiming::together;
  return sound_rhythm_influence(rhythm, effector.sound_beats, effector.sound_envelope, seconds, member, schedule);
}

inline SoundChannelInfluences sound_channel_influences(const SoundObjectIntent& effector,
    const PreparedSoundBands& prepared, double seconds, std::uint32_t member, std::size_t members, bool scalar = false) {
  SoundChannelInfluences result{};
  const auto rhythm = effector.sound_signal == SoundSignal::audio ? 0.0 : sound_effector_influence(effector, seconds, member, &prepared.rhythm, scalar);
  if (effector.sound_signal == SoundSignal::rhythm) { result.fill(rhythm); return result; }
  const auto position = members <= 1 ? 0.0 : double(member) / (members - 1) * (PreparedSoundBands::resolution - 1);
  const auto first = static_cast<std::size_t>(position), next = std::min(first + 1, PreparedSoundBands::resolution - 1);
  std::array<bool, std::tuple_size_v<SoundChannelInfluences>> routed{};
  // Time Offset and Draw Order have no dedicated band output; only All routes to them.
  constexpr std::array outputs{SoundBandOutput::position, SoundBandOutput::position, SoundBandOutput::rotation,
      SoundBandOutput::scale, SoundBandOutput::scale, SoundBandOutput::all, SoundBandOutput::source,
      SoundBandOutput::opacity, SoundBandOutput::color, SoundBandOutput::color, SoundBandOutput::color, SoundBandOutput::value,
      SoundBandOutput::all, SoundBandOutput::all, SoundBandOutput::position, SoundBandOutput::rotation,
      SoundBandOutput::rotation, SoundBandOutput::scale};
  for (const auto& band : prepared.bands) if (band.active) {
    const auto value = std::lerp(band.values[first], band.values[next], position - first);
    for (std::size_t channel = 0; channel < result.size(); ++channel)
      if (band.output == SoundBandOutput::all || band.output == outputs[channel]) {
        result[channel] += value; routed[channel] = true;
      }
  }
  for (std::size_t channel = 0; channel < result.size(); ++channel) if (routed[channel]) {
    auto& value = result[channel]; value = std::clamp(value, 0.0, 1.0);
    switch (effector.sound_signal) {
      case SoundSignal::multiply: value *= rhythm; break;
      case SoundSignal::add: value = std::min(1.0, value + rhythm); break;
      case SoundSignal::minimum: value = std::min(value, rhythm); break;
      case SoundSignal::maximum: value = std::max(value, rhythm); break;
      case SoundSignal::threshold_gate: value = value >= effector.sound_audio.gate ? rhythm : 0.0; break;
      case SoundSignal::event_gate: value = rhythm >= effector.sound_audio.gate ? value : 0.0; break;
      default: break;
    }
  }
  return result;
}

} // namespace vecto::core
