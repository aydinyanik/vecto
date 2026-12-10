#include "audio_gate_processor.hpp"
#include "audio_probe_sampler.hpp"
#include "vecto/core/animation.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
AudioGateRamp audio_gate_ramp(const AudioEffect& e, const AudioGateControl& c,
    double frame, double step, std::uint32_t rate, AudioProbeSampler* probe) {
  AudioGateRamp r; r.seconds = 1. / rate;
  const auto specs = audio_fx_numbers(AudioEffectKind::gate);
  const auto at = [&](double time) {
    auto p = e.gate;
    for (std::size_t n = 0; n < kAudioGateMembers.size(); ++n) {
      auto value = p.*kAudioGateMembers[n];
      if (c.numbers[n]) if (const auto sampled = sample_track(*c.numbers[n], time))
        if (const auto* number = std::get_if<double>(&*sampled)) value = *number;
      if (probe && !e.fields.empty()) value = probe->value(e.id, specs[n].member, value, e.filter_mode, time);
      p.*kAudioGateMembers[n] = std::clamp(value, specs[n].minimum, specs[n].maximum);
    }
    return p;
  };
  r.from = at(frame); r.to = at(frame + step); return r;
}
std::array<double, 2> process_audio_gate(const AudioGateRamp& r, std::array<double, 2> input,
    double t, double smoothing, AudioGateState& s) noexcept {
  auto& p = s.smoothed;
  for (const auto member : kAudioGateMembers) {
    const auto target = std::lerp(r.from.*member, r.to.*member, t);
    p.*member = s.initialized ? std::lerp(p.*member, target, smoothing) : target;
  }
  // Start closed, including on clip re-entry and cold seek. There is no detector
  // delay or lookahead: the same gain is applied to both channels of this sample.
  if (!s.initialized) s.attenuation_db = p.range;
  s.initialized = true;
  s.detector_db = 20. * std::log10(std::max({std::abs(input[0]), std::abs(input[1]), 1e-30}));
  if (s.detector_db >= p.threshold) { s.open = true; s.below_seconds = 0.; }
  else if (s.detector_db >= p.threshold - p.hysteresis) s.below_seconds = 0.;
  else if (s.open) {
    // Hold is a continuous below-close interval; returning to the deadband
    // cancels it. With Hold=0 the first below-close sample starts Release.
    if (s.below_seconds + 1e-12 >= .001 * p.hold) s.open = false;
    else s.below_seconds += r.seconds;
  }
  const auto target = s.open ? 0. : p.range;
  const auto milliseconds = target < s.attenuation_db ? p.attack : p.release;
  s.attenuation_db = std::lerp(s.attenuation_db, target, -std::expm1(-r.seconds / (.001 * milliseconds)));
  // Authored Range=0 is exactly dry, even while the control smoother settles.
  const bool dry = r.from.range == 0. && r.to.range == 0.;
  s.gain_reduction_db = dry ? 0. : s.attenuation_db;
  if (dry) return input;
  const auto gain = std::pow(10., -s.attenuation_db / 20.);
  return {input[0] * gain, input[1] * gain};
}
} // namespace vecto::core
