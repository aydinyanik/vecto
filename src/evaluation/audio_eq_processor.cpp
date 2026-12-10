#include "audio_eq_processor.hpp"
#include "audio_probe_sampler.hpp"
#include "vecto/core/animation.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
template<class T> T sampled(const AnimationTrack* track, double frame, T base) {
  if (track) if (const auto value = sample_track(*track, frame))
    if (const auto* typed = std::get_if<T>(&*value)) return *typed;
  return base;
}
AudioEqCoefficients coefficients(AudioEqType type, double hz, double amplitude, double q, std::uint32_t rate) {
  // Generalized TPT/ZDF SVF (Cytomic/Zavalishin). Shelves and Bell change
  // the poles as well as the output mix; no direct-form biquad histories.
  AudioEqCoefficients c;
  c.g = std::tan(std::numbers::pi * std::min(hz, .45 * rate) / rate);
  c.k = 1. / q;
  const auto a = std::sqrt(amplitude);
  switch (type) {
    case AudioEqType::bell: c.k /= a; c.band = c.k * (amplitude - 1.); break;
    case AudioEqType::low_shelf:
      c.g /= std::sqrt(a); c.band = c.k * (a - 1.); c.low = amplitude - 1.; break;
    case AudioEqType::high_shelf:
      c.g *= std::sqrt(a); c.direct = amplitude; c.band = c.k * (1. - a) * a; c.low = 1. - amplitude; break;
    case AudioEqType::low_pass: c.direct = 0.; c.low = 1.; break;
    case AudioEqType::high_pass: c.band = -c.k; c.low = -1.; break;
    case AudioEqType::band_pass: c.direct = 0.; c.band = c.k; break; // unity at centre
    case AudioEqType::notch: c.band = -c.k; break;
  }
  return c;
}
}
std::array<AudioEqRamp, kAudioEqBandCount> audio_eq_ramp(const AudioEffect& effect,
    const std::array<AudioEqControl, kAudioEqBandCount>& controls, double frame, double step, bool first,
    std::uint32_t rate, AudioProbeSampler* probe) {
  std::array<AudioEqRamp, kAudioEqBandCount> result;
  const auto previous = first ? frame : frame - step;
  for (std::size_t i = 0; i < result.size(); ++i) {
    const auto& b = effect.eq_bands[i]; const auto& c = controls[i]; auto& r = result[i];
    r.wet_from = sampled(c.enabled, previous, b.enabled) ? 1. : 0.;
    r.wet_to = sampled(c.enabled, frame, b.enabled) ? 1. : 0.;
    const auto value = [&](const AnimationTrack* track, std::string_view member, double base, double at,
                           double low, double high, bool gain = false) {
      auto v = std::clamp(sampled(track, at, base), low, high);
      if (probe && !effect.fields.empty())
        return probe->value(effect.id, std::string(kAudioEqBandPrefixes[i]) + std::string(member), v, effect.filter_mode, at);
      return gain ? std::pow(10., v / 20.) : v;
    };
    const auto at = [&](double numeric_frame, double type_frame) {
      const auto type = static_cast<AudioEqType>(sampled(c.type, type_frame, static_cast<std::int64_t>(b.type)));
      const auto hz = value(c.frequency, "frequency", b.frequency_hz, numeric_frame, 20., 20000.);
      const auto gain = value(c.gain, "gain", b.gain_db, numeric_frame, -24., 24., true);
      const auto q = value(c.q, "q", b.q, numeric_frame, .1, 18.);
      return coefficients(type, hz, gain, q, rate);
    };
    // Discrete type changes morph the positive pole coefficients and output mix
    // across one control step; numeric controls interpolate on the absolute grid.
    r.from = at(frame, previous); r.to = at(frame + step, frame);
  }
  return result;
}
std::array<double, 2> process_audio_eq(const AudioEqRamp& r, std::array<double, 2> input,
    double t, double smoothing, AudioEqState& state) noexcept {
  AudioEqCoefficients target;
  const auto lerp = [&](double AudioEqCoefficients::* member) { return std::lerp(r.from.*member, r.to.*member, t); };
  target = {lerp(&AudioEqCoefficients::g), lerp(&AudioEqCoefficients::k), lerp(&AudioEqCoefficients::direct),
      lerp(&AudioEqCoefficients::band), lerp(&AudioEqCoefficients::low)};
  if (!state.initialized) { state.coefficients = target; state.initialized = true; }
  auto& c = state.coefficients;
  const auto smooth = [&](double AudioEqCoefficients::* member) { c.*member += smoothing * (target.*member - c.*member); };
  smooth(&AudioEqCoefficients::g); smooth(&AudioEqCoefficients::k); smooth(&AudioEqCoefficients::direct);
  smooth(&AudioEqCoefficients::band); smooth(&AudioEqCoefficients::low);
  const auto a1 = 1. / (1. + c.g * (c.g + c.k)), a2 = c.g * a1, a3 = c.g * a2;
  const auto wet = std::lerp(r.wet_from, r.wet_to, t);
  for (std::size_t channel = 0; channel < input.size(); ++channel) {
    const auto x = input[channel], v3 = x - state.integrator2[channel];
    const auto band = a1 * state.integrator1[channel] + a2 * v3;
    const auto low = state.integrator2[channel] + a2 * state.integrator1[channel] + a3 * v3;
    state.integrator1[channel] = 2. * band - state.integrator1[channel];
    state.integrator2[channel] = 2. * low - state.integrator2[channel];
    // Preserve the input bits for neutral EQ, but always keep histories warm.
    if (wet != 0. && (c.direct != 1. || c.band != 0. || c.low != 0.)) {
      const auto filtered = c.direct * x + c.band * band + c.low * low;
      input[channel] = wet == 1. ? filtered : std::lerp(x, filtered, wet);
    }
  }
  return input;
}
} // namespace vecto::core
