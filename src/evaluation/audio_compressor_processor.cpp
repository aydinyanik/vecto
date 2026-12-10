#include "audio_compressor_processor.hpp"
#include "audio_probe_sampler.hpp"
#include "vecto/core/animation.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
template<class T> T sample(const AnimationTrack* track, double frame, T base) {
  if (track) if (const auto value = sample_track(*track, frame))
    if (const auto* typed = std::get_if<T>(&*value)) return *typed;
  return base;
}
// Positive attenuation in dB; quadratic soft knee centred on Threshold.
double reduction(double amplitude, const AudioCompressorParameters& p) noexcept {
  const auto over = 20. * std::log10(std::max(amplitude, 1e-30)) - p.threshold;
  const auto slope = 1. - 1. / p.ratio;
  if (over <= -.5 * p.knee) return 0.;
  if (over >= .5 * p.knee) return slope * over;
  return slope * (over + .5 * p.knee) * (over + .5 * p.knee) / (2. * p.knee);
}
}
AudioCompressorRamp audio_compressor_ramp(const AudioEffect& e, const AudioCompressorControl& c,
    double frame, double step, std::uint32_t rate, AudioProbeSampler* probe) {
  AudioCompressorRamp r; r.seconds = 1. / rate;
  const auto specs = audio_fx_numbers(AudioEffectKind::compressor);
  const auto at = [&](double time) {
    auto p = e.compressor;
    for (std::size_t n = 0; n < kAudioCompressorMembers.size(); ++n) {
      auto value = sample(c.numbers[n], time, p.*kAudioCompressorMembers[n]);
      if (probe && !e.fields.empty()) value = probe->value(e.id, specs[n].member, value, e.filter_mode, time);
      p.*kAudioCompressorMembers[n] = std::clamp(value, specs[n].minimum, specs[n].maximum);
    }
    p.stereo_link = sample(c.stereo_link, time, p.stereo_link);
    p.detection = static_cast<AudioCompressorDetection>(sample(c.detection, time, static_cast<std::int64_t>(p.detection)));
    return p;
  };
  r.from = at(frame); r.to = at(frame + step); return r;
}
std::array<double, 2> process_audio_compressor(const AudioCompressorRamp& r, std::array<double, 2> input,
    double t, double smoothing, AudioCompressorState& s) noexcept {
  auto& p = s.smoothed;
  for (const auto member : kAudioCompressorMembers) {
    const auto target = std::lerp(r.from.*member, r.to.*member, t);
    p.*member = s.initialized ? std::lerp(p.*member, target, smoothing) : target;
  }
  const auto mode = 2u * unsigned(r.from.detection) + unsigned(r.from.stereo_link);
  if (!s.initialized) s.mode = mode;
  else if (s.mode != mode) { s.mode = mode; s.fade_remaining = kAudioControlFrames; }
  s.initialized = true;
  const auto attack = -std::expm1(-r.seconds / (.001 * p.attack));
  const auto release = -std::expm1(-r.seconds / (.001 * p.release));
  const auto rms = -std::expm1(-r.seconds / kAudioCompressorRmsSeconds);
  const std::array level{std::abs(input[0]), std::abs(input[1]), std::max(std::abs(input[0]), std::abs(input[1]))};
  for (std::size_t c = 0; c < level.size(); ++c) {
    s.energy[c] = std::lerp(s.energy[c], level[c] * level[c], rms);
    for (std::size_t d = 0; d < 2; ++d) {
      auto& gain = s.reduction[d][c];
      const auto target = reduction(d == 0 ? level[c] : std::sqrt(s.energy[c]), p);
      // Smooth gain in log space, not the detector: these are precisely the
      // authored gain-reduction attack/release time constants for Peak steps.
      gain = std::lerp(gain, target, target > gain ? attack : release);
    }
  }
  auto output = input; s.gain_reduction_db = 0.;
  // Mix 0 is exactly dry, overriding smoother tails. Ratio 1 stops compressing but
  // Makeup still applies, as an output gain stage does on any ratio.
  const bool dry = r.from.mix == 0. && r.to.mix == 0.;
  for (std::size_t c = 0; c < 2; ++c) {
    auto gain = s.reduction[mode / 2][mode % 2 ? 2 : c];
    if (s.fade_remaining) gain = std::lerp(s.fade_gain[c], gain, 1. / double(s.fade_remaining));
    s.fade_gain[c] = gain;
    if (!dry) {
      s.gain_reduction_db = std::max(s.gain_reduction_db, gain);
      output[c] = input[c] * std::lerp(1., std::pow(10., (p.makeup - gain) / 20.), p.mix / 100.);
    }
  }
  if (s.fade_remaining) --s.fade_remaining;
  return output;
}
} // namespace vecto::core
