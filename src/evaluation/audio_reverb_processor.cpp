#include "audio_reverb_processor.hpp"
#include "audio_probe_sampler.hpp"
#include "vecto/core/animation.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
constexpr std::array<double, 8> lengths{1423., 1789., 1993., 2131., 2557., 2851., 3253., 3511.};
constexpr double log1000 = 6.907755278982137;
constexpr double norm = .3535533905932737622; // 1/sqrt(8)
constexpr std::array<double, 8> right{1., -1., 1., -1., 1., -1., 1., -1.};
constexpr std::array<double, 8> out_left{1., 1., -1., -1., 1., 1., -1., -1.};
constexpr std::array<double, 8> out_right{1., -1., -1., 1., 1., -1., -1., 1.};
double scale(double size) { return .5 + .015 * size; }
double length(std::size_t i, double size, double rate) {
  // Integer stationary lengths remove interpolation loss from the requested RT60.
  return std::max(1., std::round(lengths[i] * scale(size) * rate / 48000.));
}
std::size_t index(std::size_t write, std::size_t age, std::size_t size) {
  return write >= age ? write - age : write + size - age;
}
double slew(double current, double target, double smoothing) {
  return current + std::clamp(smoothing * (target - current), -kAudioReverbSlew, kAudioReverbSlew);
}
}
double audio_reverb_longest(double size) noexcept { return lengths.back() * scale(size) / 48000.; }
double audio_reverb_tail(double decay, double pre_delay, double size) noexcept {
  // Unitary scattering, unity-DC damping. Account for bounded repeated input,
  // stereo projection and one final transit, not merely an isolated impulse.
  const auto shortest = lengths.front() * scale(size) / 48000.;
  const auto accumulation = 8. / -std::expm1(-log1000 * shortest / decay);
  return std::min(kAudioReverbMaxTailSeconds, .001 * pre_delay + audio_reverb_longest(size) +
      decay * std::log(accumulation / kAudioTailFloor) / log1000);
}
AudioReverbRamp audio_reverb_ramp(const AudioEffect& e, const AudioReverbControl& c,
    double frame, double step, std::uint32_t rate, AudioProbeSampler* probe) {
  const auto specs = audio_fx_numbers(AudioEffectKind::reverb);
  const auto at = [&](double time) {
    auto p = e.reverb;
    for (std::size_t n = 0; n < kAudioReverbMembers.size(); ++n) {
      auto value = p.*kAudioReverbMembers[n];
      if (c.numbers[n]) if (const auto sampled = sample_track(*c.numbers[n], time))
        if (const auto* number = std::get_if<double>(&*sampled)) value = *number;
      if (probe && !e.fields.empty()) value = probe->value(e.id, specs[n].member, value, e.filter_mode, time);
      p.*kAudioReverbMembers[n] = std::clamp(value, specs[n].minimum, specs[n].maximum);
    }
    return p;
  };
  return {at(frame), at(frame + step), rate};
}
void AudioReverbState::prepare(std::uint32_t sample_rate) {
  if (rate == sample_rate && !pre.empty()) return;
  rate = sample_rate;
  for (std::size_t i = 0; i < lines.size(); ++i)
    lines[i].samples.resize(static_cast<std::size_t>(length(i, 100., rate)) + 2);
  pre.resize(static_cast<std::size_t>(std::ceil(.25 * rate)) + 2);
  alpha = -std::expm1(-2. * std::numbers::pi * std::min(6000., .45 * rate) / rate);
  reset();
}
void AudioReverbState::reset() noexcept {
  for (auto& line : lines) {
    std::ranges::fill(line.samples, 0.); line.write = 0; line.low = 0.;
  }
  std::ranges::fill(pre, std::array<double, 2>{}); write = 0; tick = 0; initialized = false;
}
std::size_t AudioReverbState::bytes() const noexcept {
  auto result = pre.capacity() * sizeof(pre.front());
  for (const auto& line : lines) result += line.samples.capacity() * sizeof(double);
  return result;
}
std::array<double, 2> process_audio_reverb(const AudioReverbRamp& r, std::array<double, 2> input,
    double t, double smoothing, AudioReverbState& s) noexcept {
  const bool first = !s.initialized;
  if (first) s.tick = static_cast<std::uint32_t>(std::llround(t * kAudioControlFrames)) % kAudioControlFrames;
  for (const auto member : kAudioReverbMembers) {
    const auto target = std::lerp(r.from.*member, r.to.*member, t);
    s.smooth.*member = first ? target : std::lerp(s.smooth.*member, target, smoothing);
  }
  const auto& p = s.smooth;
  const auto pre_target = .001 * p.pre_delay * r.rate;
  s.pre_samples = first ? pre_target : slew(s.pre_samples, pre_target, smoothing);
  const auto age = static_cast<std::size_t>(s.pre_samples);
  s.pre[s.write] = input;
  const auto& a = s.pre[index(s.write, age, s.pre.size())];
  const auto& b = s.pre[index(s.write, age + 1, s.pre.size())];
  std::array<double, 2> delayed{}, wet{};
  for (std::size_t c = 0; c < 2; ++c) delayed[c] = std::lerp(a[c], b[c], s.pre_samples - double(age));
  if (++s.write == s.pre.size()) s.write = 0;
  std::array<double, 8> feedback{};
  double sum{};
  for (std::size_t i = 0; i < s.lines.size(); ++i) {
    auto& line = s.lines[i];
    const auto target = length(i, p.size, r.rate);
    line.length = first ? target : slew(line.length, target, smoothing);
    // 16 exponentials/32 samples, independent of host block size. Gains use
    // the actual slewed line lengths; never a Size-independent feedback knob.
    if (first || s.tick == 0) {
      const auto exponent = -log1000 * line.length / (r.rate * p.decay);
      line.target_gain = std::exp(exponent);
      line.target_high = std::exp(exponent * .04 * p.damping);
    }
    line.gain = first ? line.target_gain : std::lerp(line.gain, line.target_gain, smoothing);
    line.high = first ? line.target_high : std::lerp(line.high, line.target_high, smoothing);
    const auto n = static_cast<std::size_t>(line.length);
    const auto y = std::lerp(line.samples[index(line.write, n, line.samples.size())],
        line.samples[index(line.write, n + 1, line.samples.size())], line.length - double(n));
    wet[0] += norm * out_left[i] * y; wet[1] += norm * out_right[i] * y;
    // Unity-DC high shelf: damping 0 bypasses; the high component receives
    // gain^(4 * damping/100). A 6 kHz one-pole splits low/high in the loop.
    line.low = std::lerp(line.low, y, s.alpha);
    feedback[i] = line.gain * std::lerp(line.low, y, line.high);
    sum += feedback[i];
  }
  // Eight-line Householder FDN (I - 2 uu^T, u=1/sqrt(8)). Orthogonal,
  // O(8) scattering; bounded fractional reads add loss rather than gain.
  for (std::size_t i = 0; i < s.lines.size(); ++i) {
    auto& line = s.lines[i];
    line.samples[line.write] = norm * (delayed[0] + right[i] * delayed[1]) + feedback[i] - .25 * sum;
    if (++line.write == line.samples.size()) line.write = 0;
  }
  s.initialized = true; s.tick = (s.tick + 1) % kAudioControlFrames;
  if (r.from.mix == 0. && r.to.mix == 0.) return input;
  const auto mid = .5 * (wet[0] + wet[1]), side = .005 * p.width * (wet[0] - wet[1]);
  wet = {mid + side, mid - side};
  for (std::size_t c = 0; c < 2; ++c) input[c] = std::lerp(input[c], wet[c], .01 * p.mix);
  return input;
}
} // namespace vecto::core
