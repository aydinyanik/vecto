#include "audio_output_processor.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace vecto::core {
ArtboardAudioOutput AudioOutputControls::at(double seconds) const noexcept {
  auto value = base;
  if (limiter) if (const auto sample = sample_track(*limiter, seconds * fps)) value.limiter = std::get<bool>(*sample);
  if (ceiling) if (const auto sample = sample_track(*ceiling, seconds * fps))
    value.ceiling_db = std::clamp(std::get<double>(*sample), kArtboardAudioCeilingMin, kArtboardAudioCeilingMax);
  return value;
}
namespace {
constexpr std::size_t page_frames = 4096, radius = kAudioOutputTruePeakRadius, phases = 8;
// Eight-phase, 32-tap Hann-windowed sinc reconstruction. Unity DC gain per
// phase; sample peaks are always included. Detector runs on the unlimited sum.
using Kernel = std::array<std::array<double, radius * 2>, phases - 1>;
Kernel kernel() {
  Kernel result{};
  for (std::size_t phase = 1; phase < phases; ++phase) {
    double sum{};
    for (std::size_t tap = 0; tap < radius * 2; ++tap) {
      const auto x = double(tap) - double(radius - 1) - double(phase) / phases;
      const auto weight = std::sin(std::numbers::pi * x) / (std::numbers::pi * x) *
          (.5 + .5 * std::cos(std::numbers::pi * x / radius));
      result[phase - 1][tap] = weight; sum += weight;
    }
    for (auto& weight : result[phase - 1]) weight /= sum;
  }
  return result;
}
double peak(std::span<const float> pcm, std::size_t frame, const Kernel& weights) {
  double result = std::max(std::abs(pcm[frame * 2]), std::abs(pcm[frame * 2 + 1]));
  for (const auto& phase : weights) {
    std::array<double, 2> value{};
    for (std::size_t tap = 0; tap < radius * 2; ++tap)
      for (std::size_t c = 0; c < 2; ++c) value[c] += phase[tap] * pcm[(frame + tap - (radius - 1)) * 2 + c];
    result = std::max({result, std::abs(value[0]), std::abs(value[1])});
  }
  return result;
}
}
struct AudioOutputProcessor::Impl {
  std::shared_ptr<const void> identity;
  std::uint32_t rate{};
  std::int64_t page{std::numeric_limits<std::int64_t>::min()}, raw_first{};
  std::vector<float> raw, output;
  std::vector<double> peaks, reduction, envelope, smooth, limited;
  std::vector<ArtboardAudioOutput> controls;
  std::array<AudioOutputStatus, page_frames> meters{};
  AudioOutputStatus status;
  Kernel weights{kernel()};
  void prepare(std::int64_t next, const AudioOutputControls& control, const Render& render) {
    const auto look = std::size_t(audio_output_latency_frames(rate) - kAudioOutputTruePeakRadius);
    const auto release = std::size_t(std::ceil(kAudioOutputReleaseSeconds * rate));
    const auto ramp = std::max(std::size_t(1), std::size_t(std::ceil(.001 * rate)));
    const auto history = release + 2 * ramp + 2 * radius;
    const auto first = next - std::int64_t(history);
    const auto count = history + page_frames + look + 2 * radius;
    std::size_t reuse{};
    if (page != std::numeric_limits<std::int64_t>::min() && next == page + std::int64_t(page_frames)) {
      reuse = count - page_frames;
      std::move(raw.begin() + page_frames * 2, raw.end(), raw.begin());
    }
    raw.resize(count * 2);
    render(double(first + std::int64_t(reuse)) / rate, std::span(raw).subspan(reuse * 2));
    raw_first = first; page = next;
    peaks.assign(count, 0.); reduction.assign(count, 0.); controls.resize(count);
    for (std::size_t i = 0; i < count; ++i) controls[i] = control.at(double(first + std::int64_t(i)) / rate);
    for (std::size_t i = radius; i + radius < count; ++i) {
      const auto p = peak(raw, i, weights); peaks[i] = p;
      const auto ceiling = std::pow(10., controls[i].ceiling_db / 20.);
      // The small reserve is applied ONLY to overloads, to cover gain-envelope
      // modulation between reconstruction phases. Unity never multiplies PCM.
      if (controls[i].limiter && p > ceiling) reduction[i] = 1. - ceiling / (p * 1.012);
    }
    // Sliding future maximum + finite linear release; two short causal box
    // filters make attack/release C1-continuous. All arithmetic restarts at the
    // canonical page boundary, including seek history (no IIR tail dependence).
    envelope.assign(count, 0.); smooth.assign(count, 0.); limited.assign(count, 0.);
    std::deque<std::size_t> maximum;
    std::size_t end{}; double held{};
    for (std::size_t i = radius; i + look < count; ++i) {
      for (; end <= i + look; ++end) {
        while (!maximum.empty() && reduction[maximum.back()] <= reduction[end]) maximum.pop_back();
        maximum.push_back(end);
      }
      while (!maximum.empty() && maximum.front() + radius < i) maximum.pop_front();
      held = std::max(reduction[maximum.front()], std::max(0., held - 1. / double(release)));
      envelope[i] = held;
    }
    const auto average = [&](const auto& input, auto& result) {
      double sum{};
      for (std::size_t i = 0; i < count; ++i) {
        sum += input[i]; if (i >= ramp) sum -= input[i - ramp];
        result[i] = std::clamp(sum / double(ramp), 0., 1.);
      }
    };
    average(envelope, smooth); average(smooth, limited);
    output.resize(count * 2);
    for (std::size_t i = 0; i < count; ++i) for (std::size_t c = 0; c < 2; ++c) {
      const auto gain = controls[i].limiter ? 1. - limited[i] : 1.;
      const auto sample = raw[i * 2 + c];
      output[i * 2 + c] = gain == 1. ? sample : float(sample * gain);
    }
    for (std::size_t i = 0; i < page_frames; ++i) {
      const auto at = history + i;
      auto& meter = meters[i]; meter = {};
      meter.input_peak = peaks[at]; meter.output_peak = peak(output, at, weights);
      meter.reached_ceiling = controls[at].limiter && peaks[at] >= std::pow(10., controls[at].ceiling_db / 20.);
      meter.clamped = std::abs(output[at * 2]) > 1.f || std::abs(output[at * 2 + 1]) > 1.f;
    }
    for (auto& sample : output) sample = std::clamp(sample, -1.f, 1.f);
  }
};
AudioOutputProcessor::AudioOutputProcessor() : impl_(std::make_unique<Impl>()) {}
AudioOutputProcessor::~AudioOutputProcessor() = default;
std::unique_ptr<AudioOutputProcessor> AudioOutputProcessor::snapshot(std::shared_ptr<const void> identity) const {
  auto copy = std::make_unique<AudioOutputProcessor>();
  *copy->impl_ = *impl_; copy->impl_->identity = std::move(identity);
  return copy;
}
bool AudioOutputProcessor::covers(double seconds) const noexcept {
  const auto frame = std::llround(seconds * impl_->rate);
  return impl_->rate && frame >= impl_->page && frame < impl_->page + std::int64_t(page_frames);
}
double AudioOutputProcessor::continuation_seconds() const noexcept {
  return impl_->rate ? double(impl_->raw_first + std::int64_t(impl_->raw.size() / 2)) / impl_->rate : 0.;
}
void AudioOutputProcessor::render(std::shared_ptr<const void> identity, const AudioOutputControls& control,
    double seconds, std::span<float> output, std::uint32_t rate, const Render& render) {
  std::ranges::fill(output, 0.f);
  if (!rate || !std::isfinite(seconds)) return;
  if (rate > 384000 || std::abs(seconds * rate) > double(INT64_MAX / 2)) throw std::runtime_error("Audio output range is too large");
  auto& s = *impl_;
  if (s.identity != identity || s.rate != rate) {
    s.identity = std::move(identity); s.rate = rate; s.page = std::numeric_limits<std::int64_t>::min();
  }
  s.status.reached_ceiling = s.status.clamped = false;
  s.status.input_peak = s.status.output_peak = 0.;
  const auto first = std::llround(seconds * rate);
  for (std::size_t i = 0; i < output.size() / 2;) {
    const auto frame = first + std::int64_t(i);
    const auto page = std::int64_t(std::floor(double(frame) / page_frames)) * std::int64_t(page_frames);
    if (page != s.page) s.prepare(page, control, render);
    const auto offset = std::size_t(frame - page), count = std::min(page_frames - offset, output.size() / 2 - i);
    const auto raw_offset = std::size_t(frame - s.raw_first);
    std::copy_n(s.output.begin() + raw_offset * 2, count * 2, output.begin() + i * 2);
    for (std::size_t j = 0; j < count; ++j) {
      const auto& meter = s.meters[offset + j];
      s.status.input_peak = std::max(s.status.input_peak, meter.input_peak);
      s.status.output_peak = std::max(s.status.output_peak, meter.output_peak);
      s.status.reached_ceiling |= meter.reached_ceiling; s.status.clamped |= meter.clamped;
    }
    i += count;
  }
  s.status.ceiling_blocks += s.status.reached_ceiling; s.status.clamped_blocks += s.status.clamped;
  s.status.recent_peak = std::max(s.status.output_peak,
      s.status.recent_peak * std::exp(-double(output.size() / 2) / (.3 * rate)));
}
AudioOutputStatus AudioOutputProcessor::status() const noexcept { return impl_->status; }
std::size_t AudioOutputProcessor::bytes() const noexcept {
  const auto& s = *impl_;
  return sizeof(Impl) + (s.raw.capacity() + s.output.capacity()) * sizeof(float) +
      (s.peaks.capacity() + s.reduction.capacity() + s.envelope.capacity() + s.smooth.capacity() + s.limited.capacity()) * sizeof(double) +
      s.controls.capacity() * sizeof(ArtboardAudioOutput);
}
} // namespace vecto::core
