#include "audio_distortion_processor.hpp"
#include "audio_probe_sampler.hpp"
#include "audio_wah_processor.hpp"
#include "vecto/core/animation.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace vecto::core {
namespace {
// 12-coefficient elliptic half-band: six first-order allpasses per phase.
// H(z) = (A(z^2) + z^-1 B(z^2))/2. Interpolation evaluates both phases;
// decimation selects the odd output, B(even) + A(odd), with no buffered frame.
// Each allpass is (a + z^-1)/(1 + a*z^-1), implemented in transposed form.
constexpr std::array coefficients{
    .036681502163648017, .13654762463195771, .27463175937945410, .42313861743656667,
    .56109896978791948, .67754004997416160, .76974183386226600, .83988962484963800,
    .89226081800387890, .93154195996318390, .96209454837808400, .98781637073289710};
constexpr std::size_t factor = 1U << kAudioDistortionStages;
double phase(double x, AudioDistortionState::HalfBand& s, std::size_t branch) noexcept {
  for (auto i = branch; i < coefficients.size(); i += 2) {
    const auto y = coefficients[i] * x + s.memory[i];
    s.memory[i] = x - coefficients[i] * y; x = y;
  }
  return x;
}
double shape(double x, AudioDistortionType type) noexcept {
  switch (type) {
  case AudioDistortionType::soft_clip: return std::tanh(x);
  case AudioDistortionType::hard_clip: return std::clamp(x, -1., 1.);
  case AudioDistortionType::foldback: {
    const auto period = std::fmod(x + 1., 4.);
    return 1. - std::abs((period < 0. ? period + 4. : period) - 2.);
  }
  case AudioDistortionType::bit_crush:
  case AudioDistortionType::rate_reduction: break;
  }
  return x;
}
double crush(double x, double bits) noexcept {
  if (x == 0.) return 0.; // Preserve silence, including at one bit.
  const auto quantize = [x](double depth) {
    const auto step = 2. / (std::exp2(depth) - 1.);
    return std::copysign(std::min(1., (std::floor(std::min(std::abs(x), 1.) / step) + .5) * step), x);
  };
  const auto lower = std::floor(bits);
  // Fixed thresholds at each integer depth; crossfading adjacent quantisers
  // avoids moving-threshold jumps on a constant input when Bits is animated.
  return std::lerp(quantize(lower), quantize(std::min(24., lower + 1.)), bits - lower);
}
}
AudioDistortionRamp audio_distortion_ramp(const AudioEffect& e, const AudioDistortionControl& c,
    double frame, double step, std::uint32_t rate, AudioProbeSampler* probe, AudioWahPhase* cache,
    std::stop_token stop, bool integrate) {
  const auto specs = audio_fx_numbers(AudioEffectKind::distortion);
  const auto number = [&](std::size_t n, double time) {
    auto value = e.distortion.*kAudioDistortionMembers[n];
    if (c.numbers[n]) if (const auto v = sample_track(*c.numbers[n], time))
      if (const auto* numeric = std::get_if<double>(&*v)) value = *numeric;
    if (probe && !e.fields.empty()) value = probe->value(e.id, specs[n].member, value, e.filter_mode, time);
    return std::clamp(value, specs[n].minimum, specs[n].maximum);
  };
  const auto at = [&](double time) {
    auto p = e.distortion;
    if (c.type) if (const auto v = sample_track(*c.type, time))
      if (const auto* type = std::get_if<std::int64_t>(&*v)) p.type = static_cast<AudioDistortionType>(*type);
    for (std::size_t n = 0; n < kAudioDistortionMembers.size(); ++n) p.*kAudioDistortionMembers[n] = number(n, time);
    return p;
  };
  AudioDistortionRamp result{at(frame), at(frame + step), rate};
  if (!integrate) return result;
  const auto block = std::max<std::int64_t>(0, std::llround((frame - c.start_frame) / step));
  const auto seconds = double(kAudioControlFrames) / rate;
  // Deliberate aliasing: cap only at the output sampling rate, with no
  // anti-alias filter or oversampling. Reuse the bounded worker phase cache.
  const auto hz = [&](double time) { return std::min(double(rate), number(6, time)); };
  result.previous_rate = hz(block ? frame - step : frame);
  const bool driven = c.numbers[6] || (probe && std::ranges::any_of(e.fields, [](const auto& f) {
    return f.target_properties.empty() || std::ranges::find(f.target_properties, "distortion.rate") != f.target_properties.end();
  }));
  if (!driven) { result.phase = std::fmod(double(block) * seconds * hz(frame), 1.); return result; }
  if (cache && cache->rate != rate) { cache->blocks.clear(); cache->rate = rate; }
  std::int64_t begin{}; double clock{};
  if (cache) {
    auto it = cache->blocks.upper_bound(block);
    if (it != cache->blocks.begin()) { --it; begin = it->first; clock = it->second; }
  }
  auto a = hz(c.start_frame + double(begin) * step);
  for (auto b = begin; b < block; ++b) {
    if (b % 1024 == 0 && stop.stop_requested()) throw std::runtime_error("Distortion clock preparation cancelled");
    const auto next = hz(c.start_frame + double(b + 1) * step);
    clock = std::fmod(clock + .5 * (a + next) * seconds, 1.); a = next;
    if (cache && (b + 1) % 1024 == 0) cache->blocks[b + 1] = clock;
    if (cache && cache->blocks.size() > 128) cache->blocks.erase(cache->blocks.begin());
  }
  result.phase = clock;
  if (cache) {
    cache->blocks[block] = clock;
    if (cache->blocks.size() > 128) cache->blocks.erase(cache->blocks.begin());
  }
  return result;
}
double audio_distortion_history(std::uint32_t rate, double tone, bool biased) noexcept {
  // 32 e-folds per serial bank bounds initial-state uncertainty, including
  // maximum Drive/Output. Higher-rate banks have proportionally shorter poles.
  double seconds{}, scale = 1.;
  for (std::size_t i = 0; i < kAudioDistortionStages; ++i, scale *= .5)
    seconds += 2. * scale * 32. / (-std::log(coefficients.back()) * rate);
  return seconds + 32. / (2. * std::numbers::pi * std::min(tone, .45 * rate)) +
      (biased ? 32. / (2. * std::numbers::pi * 20.) : 0.);
}
std::array<double, 2> process_audio_distortion(const AudioDistortionRamp& r, std::array<double, 2> input,
    double t, double smoothing, AudioDistortionState& s) noexcept {
  const bool first = !s.initialized;
  for (const auto member : kAudioDistortionMembers) {
    const auto target = std::lerp(r.from.*member, r.to.*member, t);
    s.smooth.*member = first ? target : std::lerp(s.smooth.*member, target, smoothing);
  }
  const auto dc_target = r.from.bias != 0. || r.to.bias != 0. ? 1. : 0.;
  s.dc_mix = first ? dc_target : std::lerp(s.dc_mix, dc_target, smoothing);
  if (first) {
    s.dc_alpha = -std::expm1(-2. * std::numbers::pi * 20. / r.rate);
    s.type = r.from.type; s.weights[std::size_t(s.type)] = 1.;
    s.transition = kAudioControlFrames;
  }
  if (r.from.type != s.type) {
    s.previous = s.weights; s.type = r.from.type; s.transition = 0;
  }
  if (s.transition < kAudioControlFrames) {
    for (std::size_t i = 0; i < s.weights.size(); ++i)
      s.weights[i] = std::lerp(s.previous[i], i == std::size_t(s.type) ? 1. : 0., double(s.transition) / kAudioControlFrames);
    ++s.transition;
  } else {
    s.weights.fill(0.); s.weights[std::size_t(s.type)] = 1.;
  }
  const auto& p = s.smooth;
  const auto drive = std::pow(10., p.drive / 20.), output = std::pow(10., p.output / 20.);
  const auto tone = -std::expm1(-2. * std::numbers::pi * std::min(p.tone, .45 * r.rate) / r.rate);
  const auto a = std::min(double(r.rate), r.from.rate), b = std::min(double(r.rate), r.to.rate);
  const auto phase_at = [&](double fraction) {
    return r.phase + double(kAudioControlFrames) / r.rate * (a * fraction + .5 * (b - a) * fraction * fraction);
  };
  const auto previous_phase = t == 0. ? r.phase - (a - (a - r.previous_rate) / (2. * kAudioControlFrames)) / r.rate :
      phase_at(t - 1. / kAudioControlFrames);
  const bool capture = first || std::floor(phase_at(t) + 1e-9) > std::floor(previous_phase + 1e-9);
  auto result = input;
  for (std::size_t c = 0; c < input.size(); ++c) {
    auto& channel = s.channels[c];
    std::array<double, factor> high{}, next{}; high[0] = input[c];
    std::size_t count = 1;
    for (auto& stage : channel.up) {
      for (std::size_t i = 0; i < count; ++i) {
        next[2 * i] = phase(high[i], stage, 0); next[2 * i + 1] = phase(high[i], stage, 1);
      }
      count *= 2; high = next;
    }
    double wet{};
    // All Types stay warm so keyed/live Type edits crossfade existing outputs.
    for (std::size_t type = 0; type < channel.banks.size(); ++type) {
      auto& bank = channel.banks[type]; auto shaped = high;
      const auto mode = static_cast<AudioDistortionType>(type);
      const auto bias = p.bias * .01;
      // Remove the silence offset immediately; the high-pass below removes
      // the additional signal-dependent DC produced by even harmonics.
      if (mode == AudioDistortionType::bit_crush) {
        shaped[0] = crush(input[c] * drive + bias, p.bits) - crush(bias, p.bits);
      } else if (mode == AudioDistortionType::rate_reduction) {
        if (capture) channel.held = input[c] * drive + bias;
        shaped[0] = channel.held - bias;
      } else {
        const auto silence = shape(bias, mode);
        for (auto& x : shaped) x = shape(x * drive + bias, mode) - silence;
        count = factor;
        for (std::size_t stage = kAudioDistortionStages; stage-- > 0;) {
          for (std::size_t i = 0; i < count / 2; ++i)
            shaped[i] = .5 * (phase(shaped[2 * i], bank.down[stage], 1) + phase(shaped[2 * i + 1], bank.down[stage], 0));
          count /= 2;
        }
      }
      // Matched-z 20 Hz high-pass via a continuously warm DC estimate. At
      // Bias 0 the estimate is not subtracted: no unnecessary bass filtering.
      bank.dc += s.dc_alpha * (shaped[0] - bank.dc);
      bank.tone += tone * (shaped[0] - s.dc_mix * bank.dc - bank.tone);
      wet += s.weights[type] * bank.tone;
    }
    if (p.mix != 0.) result[c] = std::lerp(input[c], wet * output, p.mix * .01);
  }
  s.initialized = true;
  return result;
}
} // namespace vecto::core
