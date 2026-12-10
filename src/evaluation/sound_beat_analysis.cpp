#include "vecto/core/sound_audio.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace vecto::core {
namespace {
void check_beat_stop(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Audio preparation cancelled");
}
double correlation(std::span<const double> signal, double lag) {
  double sum{}, a{}, b{};
  for (std::size_t i = static_cast<std::size_t>(std::ceil(lag)); i < signal.size(); ++i) {
    const double at = double(i) - lag;
    const auto index = static_cast<std::size_t>(at);
    const double other = std::lerp(signal[index], signal[std::min(index + 1, signal.size() - 1)], at - index);
    sum += signal[i] * other; a += signal[i] * signal[i]; b += other * other;
  }
  return a * b > 1e-20 ? sum / std::sqrt(a * b) : 0.0;
}
struct Onset { double time, weight; };
double phase_distance(double time, double phase, double period) {
  return std::abs(std::remainder(time - phase, period));
}
} // namespace

SoundBeatAnalysis analyze_sound_beats(const SoundAudioData& data, std::stop_token stop) {
  check_beat_stop(stop);
  SoundBeatAnalysis result;
  if (data.duration < 3.0 || !data.sample_rate || !data.hop_samples || data.spectra.size() < 8) return result;
  const double step = double(data.hop_samples) / data.sample_rate;
  const auto count = data.spectra.size();
  std::vector<double> flux(count), energy(count), prefix(count + 1), signal(count);
  std::array<double, kSoundSpectrumCells> previous{};
  for (std::size_t i = 0; i < count; ++i) {
    if ((i & 255) == 0) check_beat_stop(stop);
    for (std::size_t band = 1; band < kSoundSpectrumCells; ++band) {
      const double power = std::max(0.0, double(data.spectra[i].power[band]));
      energy[i] += power;
      const double magnitude = std::log1p(16.0 * std::sqrt(power));
      flux[i] += std::max(0.0, magnitude - previous[band]); previous[band] = magnitude;
    }
    prefix[i + 1] = prefix[i] + flux[i];
  }
  if (*std::max_element(energy.begin(), energy.end()) < 1e-8) return result;
  const auto radius = std::max<std::size_t>(1, std::size_t(0.25 / step));
  double peak{};
  for (std::size_t i = 0; i < count; ++i) {
    const auto begin = i > radius ? i - radius : 0;
    const auto end = std::min(count, i + radius + 1);
    signal[i] = std::max(0.0, flux[i] - 1.25 * (prefix[end] - prefix[begin]) / (end - begin));
    peak = std::max(peak, signal[i]);
  }
  if (peak < 1e-5) return result;
  for (auto& value : signal) value /= peak;
  std::vector<Onset> onsets;
  const auto energy_radius = std::max<std::size_t>(1, std::size_t(std::ceil(2048.0 / data.hop_samples)));
  for (std::size_t i = 1; i + 1 < count; ++i) {
    if (signal[i] < 0.08 || signal[i] < signal[i - 1] || signal[i] <= signal[i + 1]) continue;
    auto strongest = i;
    for (auto j = i + 1; j < std::min(count, i + energy_radius + 1); ++j)
      if (energy[j] > energy[strongest]) strongest = j;
    double refinement{};
    if (strongest && strongest + 1 < count) {
      const double curvature = energy[strongest - 1] - 2 * energy[strongest] + energy[strongest + 1];
      if (curvature < -1e-12) refinement = std::clamp(0.5 * (energy[strongest - 1] - energy[strongest + 1]) / curvature, -0.5, 0.5);
    }
    const Onset onset{(strongest + refinement) * step, signal[i]};
    if (onset.time >= data.duration) continue;
    if (!onsets.empty() && onset.time - onsets.back().time < 0.12) {
      if (onset.weight > onsets.back().weight) onsets.back() = onset;
    } else onsets.push_back(onset);
  }
  if (onsets.size() < 4) return result;
  double best{}, best_correlation{}, bpm{};
  for (double candidate = 45.0; candidate <= 240.0; candidate += 0.25) {
    check_beat_stop(stop);
    const double lag = 60.0 / (candidate * step);
    const double corr = correlation(signal, lag);
    // Penalize a repeated half-period; retain an explicit half/double correction in UI.
    const double score = 0.8 * corr + 0.2 * correlation(signal, 2 * lag) - 0.15 * correlation(signal, lag / 2);
    if (score > best) { best = score; best_correlation = corr; bpm = candidate; }
  }
  if (best_correlation < 0.18 || !bpm) return result;
  double period = 60.0 / bpm, phase{}, phase_score{};
  for (int bin = 0; bin < 256; ++bin) {
    check_beat_stop(stop);
    const double candidate = period * bin / 256.0;
    double score{};
    for (const auto& onset : onsets) {
      const double distance = phase_distance(onset.time, candidate, period) / (period * 0.08);
      score += onset.weight * std::exp(-0.5 * distance * distance);
    }
    if (score > phase_score) { phase_score = score; phase = candidate; }
  }
  check_beat_stop(stop);
  // Fit the aligned onsets to beat indices, avoiding the 50 Hz lag-quantization bias.
  double weight{}, x{}, y{}, xx{}, xy{};
  std::size_t aligned{};
  for (const auto& onset : onsets) if (phase_distance(onset.time, phase, period) < period * 0.12) {
    const double index = std::round((onset.time - phase) / period);
    weight += onset.weight; x += onset.weight * index; y += onset.weight * onset.time;
    xx += onset.weight * index * index; xy += onset.weight * index * onset.time; ++aligned;
  }
  const double denominator = weight * xx - x * x;
  if (aligned < 4 || denominator <= 1e-9) return result;
  const double refined = (weight * xy - x * y) / denominator;
  if (std::abs(refined / period - 1.0) < 0.02) {
    period = refined; phase = std::fmod((y - period * x) / weight, period);
    if (phase < 0) phase += period;
  }
  auto first = std::ranges::find_if(onsets, [&](const auto& onset) { return phase_distance(onset.time, phase, period) < period * 0.12; });
  if (first == onsets.end()) return result;
  result.first_beat_seconds = std::max(0.0, phase + std::round((first->time - phase) / period) * period);
  result.bpm = 60.0 / period;
  const double coverage = double(aligned) / std::max(1.0, (onsets.back().time - first->time) / period + 1.0);
  result.confidence = std::clamp(best_correlation * std::min(1.0, coverage) * std::sqrt(double(aligned) / onsets.size()), 0.0, 1.0);
  for (double time = result.first_beat_seconds; time < data.duration; time += period) result.beats.push_back(time);
  return result;
}
} // namespace vecto::core
