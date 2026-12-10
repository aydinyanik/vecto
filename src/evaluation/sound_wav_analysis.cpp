#include "vecto/core/sound_audio.hpp"
#include "sound_pcm.hpp"
#include <algorithm>
#include <bit>
#include <complex>
#include <numbers>
#include <stdexcept>

namespace vecto::core {
namespace {
constexpr std::size_t window_size = 4096;
void check_stop(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Audio preparation cancelled");
}
std::uint32_t little(std::span<const std::uint8_t> bytes, std::size_t at, std::size_t count) {
  if (at > bytes.size() || count > bytes.size() - at) throw std::runtime_error("Truncated WAV chunk");
  std::uint32_t result{};
  for (std::size_t i = 0; i < count; ++i) result |= std::uint32_t(bytes[at + i]) << (8 * i);
  return result;
}
bool tag(std::span<const std::uint8_t> bytes, std::size_t at, std::string_view text) {
  return at <= bytes.size() && text.size() <= bytes.size() - at &&
      std::equal(text.begin(), text.end(), bytes.begin() + at);
}
struct Wave final {
  std::span<const std::uint8_t> samples;
  std::uint32_t rate{}, channels{}, bits{}, format{}, stride{};
  [[nodiscard]] std::size_t frames() const { return samples.size() / stride; }
  double sample(std::size_t frame, std::size_t channel) const {
    const double number = decode_sound_pcm(samples, frame * stride + channel * (bits / 8), bits, format);
    if (!std::isfinite(number) || std::abs(number) > 1'000'000.0)
      throw std::runtime_error("WAV contains nonfinite or excessive floating-point samples");
    return number;
  }
};
Wave parse(std::span<const std::uint8_t> bytes, std::stop_token stop) {
  if (bytes.size() > 128ULL * 1024 * 1024) throw std::runtime_error("WAV exceeds the 128 MiB source limit");
  if (bytes.size() < 12 || !tag(bytes, 0, "RIFF") || !tag(bytes, 8, "WAVE"))
    throw std::runtime_error("Use a little-endian RIFF/WAVE PCM or float32 file");
  const auto end = std::uint64_t(little(bytes, 4, 4)) + 8;
  if (end < 12 || end > bytes.size()) throw std::runtime_error("Truncated WAV RIFF payload");
  Wave wave;
  bool format_seen{}, data_seen{};
  for (std::size_t at = 12; at < end;) {
    check_stop(stop);
    if (end - at < 8) throw std::runtime_error("Truncated WAV chunk header");
    const auto size = little(bytes, at + 4, 4);
    const auto next = std::uint64_t(at) + 8 + size + (size & 1U);
    if (next > end) throw std::runtime_error("Truncated WAV chunk or padding");
    if (tag(bytes, at, "fmt ")) {
      if (format_seen || size < 16) throw std::runtime_error("Invalid WAV format chunk");
      format_seen = true;
      wave.format = little(bytes, at + 8, 2); wave.channels = little(bytes, at + 10, 2);
      wave.rate = little(bytes, at + 12, 4); wave.stride = little(bytes, at + 20, 2);
      wave.bits = little(bytes, at + 22, 2);
      if ((wave.format != 1 && wave.format != 3) ||
          (wave.format == 3 && wave.bits != 32) ||
          (wave.bits != 8 && wave.bits != 16 && wave.bits != 24 && wave.bits != 32))
        throw std::runtime_error("Unsupported WAV encoding; export PCM 8/16/24/32-bit or IEEE float32 (not extensible/compressed)");
      if (wave.channels < 1 || wave.channels > 2 || wave.rate < 8000 || wave.rate > 96000)
        throw std::runtime_error("WAV requires mono/stereo at 8–96 kHz");
      if (wave.stride != wave.channels * wave.bits / 8 ||
          little(bytes, at + 16, 4) != wave.rate * wave.stride)
        throw std::runtime_error("Invalid WAV block alignment or byte rate");
    } else if (tag(bytes, at, "data")) {
      if (data_seen) throw std::runtime_error("Multiple WAV data chunks are unsupported; export one continuous clip");
      data_seen = true; wave.samples = bytes.subspan(at + 8, size);
    }
    at = static_cast<std::size_t>(next);
  }
  if (!format_seen || !data_seen || wave.samples.empty() || wave.samples.size() % wave.stride)
    throw std::runtime_error("WAV needs a valid format and complete nonempty sample frames");
  if (double(wave.frames()) / wave.rate > 600.0) throw std::runtime_error("WAV exceeds the ten-minute analysis limit");
  return wave;
}
void fft(std::array<std::complex<double>, window_size>& values) {
  for (std::size_t i = 1, j = 0; i < window_size; ++i) {
    auto bit = window_size >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(values[i], values[j]);
  }
  for (std::size_t width = 2; width <= window_size; width *= 2) {
    const auto root = std::polar(1.0, -2.0 * std::numbers::pi / double(width));
    for (std::size_t start = 0; start < window_size; start += width) {
      std::complex<double> factor{1.0, 0.0};
      for (std::size_t j = 0; j < width / 2; ++j) {
        const auto a = values[start + j], b = factor * values[start + j + width / 2];
        values[start + j] = a + b; values[start + j + width / 2] = a - b;
        factor *= root;
      }
    }
  }
}
} // namespace

std::shared_ptr<const SoundAudioData> analyze_sound_wav(std::span<const std::uint8_t> bytes,
                                                      std::stop_token stop) {
  check_stop(stop);
  const auto wave = parse(bytes, stop);
  auto result = std::make_shared<SoundAudioData>();
  result->sample_rate = wave.rate; result->channels = wave.channels;
  result->pcm_format = static_cast<std::uint16_t>(wave.format);
  result->pcm_bits = static_cast<std::uint16_t>(wave.bits);
  result->hop_samples = std::max(1U, wave.rate / 50);
  result->duration = double(wave.frames()) / wave.rate;
  const auto streams = wave.channels == 2 ? 4U : 1U;
  const auto max_frames = (64ULL * 1024 * 1024 - 2048 * sizeof(SoundWaveformBucket) - sizeof(SoundAudioData)) /
      (streams * sizeof(SoundSpectrumFrame));
  result->hop_samples = std::max(result->hop_samples,
      static_cast<std::uint32_t>((wave.frames() + max_frames - 2) / (max_frames - 1)));
  const auto count = (wave.frames() + result->hop_samples - 1) / result->hop_samples + 1;
  if (count * streams * sizeof(SoundSpectrumFrame) + 2048 * sizeof(SoundWaveformBucket) + sizeof(SoundAudioData) > 64ULL * 1024 * 1024)
    throw std::runtime_error("WAV analysis exceeds the 64 MiB per-source limit");
  result->spectra.resize(count);
  if (wave.channels == 2) for (auto& stream : result->stereo) stream.resize(count);
  result->waveform.resize(std::min<std::size_t>(2048, wave.frames()));
  result->edges[0] = 0.0;
  for (std::size_t i = 1; i <= kSoundSpectrumCells; ++i)
    result->edges[i] = 20.0 * std::pow((wave.rate * 0.5) / 20.0, double(i - 1) / (kSoundSpectrumCells - 1));
  std::array<double, window_size> window;
  double window_sum{}, window_power{};
  for (std::size_t i = 0; i < window_size; ++i) {
    window[i] = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * double(i) / window_size);
    window_sum += window[i]; window_power += window[i] * window[i];
  }
  for (std::size_t frame = 0; frame < wave.frames(); ++frame) {
    if ((frame & 4095) == 0) check_stop(stop);
    auto& bucket = result->waveform[frame * result->waveform.size() / wave.frames()];
    for (std::size_t channel = 0; channel < wave.channels; ++channel) {
      const auto value = static_cast<float>(wave.sample(frame, channel));
      bucket.minimum = std::min(bucket.minimum, value); bucket.maximum = std::max(bucket.maximum, value);
    }
  }
  std::array<std::size_t, window_size / 2 + 1> cells;
  for (std::size_t bin = 0; bin < cells.size(); ++bin) {
    const double hz = double(bin) * wave.rate / window_size;
    const auto edge = std::upper_bound(result->edges.begin(), result->edges.end(), hz);
    cells[bin] = std::min(kSoundSpectrumCells - 1, std::size_t(edge - result->edges.begin() - 1));
  }
  std::array<std::complex<double>, window_size> values;
  std::array<std::complex<double>, window_size / 2 + 1> left;
  for (std::size_t index = 0; index < count; ++index) {
    check_stop(stop);
    auto& spectrum = result->spectra[index];
    for (std::size_t channel = 0; channel < wave.channels; ++channel) {
      const auto first = std::int64_t(index * result->hop_samples) - std::int64_t(window_size / 2);
      for (std::size_t i = 0; i < window_size; ++i) {
        const auto at = first + std::int64_t(i);
        values[i] = at < 0 || at >= std::int64_t(wave.frames()) ? 0.0 : wave.sample(std::size_t(at), channel) * window[i];
      }
      fft(values);
      for (std::size_t bin = 0; bin < cells.size(); ++bin) {
        const double factor = bin == 0 || bin == window_size / 2 ? 1.0 : 2.0;
        const auto accumulate = [&](SoundSpectrumFrame& target, std::complex<double> value) {
          target.power[cells[bin]] += static_cast<float>(factor * std::norm(value) / (window_size * window_power));
          const auto amplitude = static_cast<float>(factor * std::abs(value) / window_sum);
          if (amplitude > target.peak[cells[bin]]) {
            target.peak[cells[bin]] = amplitude;
            target.peak_hz[cells[bin]] = static_cast<float>(double(bin) * wave.rate / window_size);
          }
        };
        if (wave.channels == 2) {
          accumulate(result->stereo[channel][index], values[bin]);
          if (channel == 0) left[bin] = values[bin];
          else accumulate(result->stereo[2][index], (left[bin] - values[bin]) * 0.5);
        }
        spectrum.power[cells[bin]] += static_cast<float>(factor * std::norm(values[bin]) /
            (window_size * window_power * wave.channels));
        const auto amplitude = static_cast<float>(factor * std::abs(values[bin]) / window_sum);
        if (amplitude > spectrum.peak[cells[bin]]) {
          spectrum.peak[cells[bin]] = amplitude;
          spectrum.peak_hz[cells[bin]] = static_cast<float>(double(bin) * wave.rate / window_size);
        }
      }
    }
  }
  for (std::size_t channel = 0; channel < streams; ++channel) {
    const auto& frames = channel == 0 ? result->spectra : result->stereo[channel - 1];
    auto& reference = result->reference[channel];
    for (const auto& frame : frames) {
      check_stop(stop);
      for (std::size_t cell = 0; cell < kSoundSpectrumCells; ++cell) {
        reference.power[cell] = std::max(reference.power[cell], frame.power[cell]);
        reference.peak[cell] = std::max(reference.peak[cell], frame.peak[cell]);
      }
    }
  }
  check_stop(stop);
  result->beat_analysis = analyze_sound_beats(*result, stop);
  result->pcm.assign(wave.samples.begin(), wave.samples.end());
  build_sound_peaks(*result, stop);
  check_stop(stop);
  if (result->bytes() > kSoundAudioDataLimit) throw std::runtime_error("WAV preview and analysis exceed the 160 MiB source limit");
  return result;
}
} // namespace vecto::core
