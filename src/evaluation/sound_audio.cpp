#include "vecto/core/sound_audio.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace vecto::core {
namespace {
struct WavSource final {
  std::filesystem::path path;
  std::filesystem::file_time_type modified;
  std::string fingerprint;
};
WavSource read_wav_source(std::string_view locator, std::vector<std::uint8_t>* bytes, std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Audio preparation cancelled");
  WavSource source;
  source.path = std::filesystem::path(std::u8string(locator.begin(), locator.end()));
  std::error_code error;
  source.modified = std::filesystem::last_write_time(source.path, error);
  if (error) throw std::runtime_error("Missing or unreadable WAV — use Load / Relink WAV to repair the source");
  std::ifstream file(source.path, std::ios::binary | std::ios::ate);
  if (!file) throw std::runtime_error("Cannot open WAV source");
  const auto size = file.tellg();
  if (size <= 0 || size > 128LL * 1024 * 1024) throw std::runtime_error("WAV is empty or exceeds the 128 MiB source limit");
  const auto count = static_cast<std::size_t>(size);
  if (bytes) bytes->resize(count);
  file.seekg(0);
  std::array<std::uint8_t, 65536> buffer{};
  std::uint64_t hash = 14695981039346656037ULL;
  for (std::size_t at = 0; at < count;) {
    if (stop.stop_requested()) throw std::runtime_error("Audio preparation cancelled");
    const auto length = std::min(buffer.size(), count - at);
    auto* target = bytes ? bytes->data() + at : buffer.data();
    file.read(reinterpret_cast<char*>(target), static_cast<std::streamsize>(length));
    if (!file) throw std::runtime_error("WAV changed while reading; retry Update WAV");
    for (std::size_t i = 0; i < length; ++i) { hash ^= target[i]; hash *= 1099511628211ULL; }
    at += length;
  }
  if (std::filesystem::last_write_time(source.path) != source.modified || std::filesystem::file_size(source.path) != count)
    throw std::runtime_error("WAV changed while reading; retry Update WAV");
  std::ostringstream fingerprint;
  fingerprint << "wav-fnv1a64:" << std::hex << std::setfill('0') << std::setw(16) << hash << ':' << count;
  source.fingerprint = fingerprint.str();
  return source;
}
}
std::string sound_audio_fingerprint(std::string_view locator, std::stop_token stop) {
  return read_wav_source(locator, nullptr, stop).fingerprint;
}
PreparedSoundAudio prepare_sound_audio(SoundAudioSource source, bool accept_changes, std::stop_token stop) {
  PreparedSoundAudio result; result.source = std::move(source);
  try {
    std::vector<std::uint8_t> bytes;
    const auto file = read_wav_source(result.source.locator, &bytes, stop);
    if (!accept_changes && file.fingerprint != result.source.fingerprint)
      throw std::runtime_error("Linked WAV changed — use Update WAV or Relink to accept it");
    result.source.fingerprint = file.fingerprint;
    result.data = analyze_sound_wav(bytes, stop);
    if (std::filesystem::last_write_time(file.path) != file.modified)
      throw std::runtime_error("WAV changed during analysis; retry Update WAV");
  } catch (const std::exception& error) {
    result.data.reset(); result.error = error.what(); result.cancelled = stop.stop_requested();
  }
  return result;
}
void SoundAudioJob::start(SoundAudioSource source, bool accept_changes) {
  worker_.request_stop();
  if (worker_.joinable()) worker_.join();
  { std::lock_guard lock(mutex_); result_.reset(); }
  worker_ = std::jthread([this, source = std::move(source), accept_changes](std::stop_token stop) mutable {
    auto result = prepare_sound_audio(std::move(source), accept_changes, stop);
    std::lock_guard lock(mutex_); result_ = std::move(result);
  });
}
std::optional<PreparedSoundAudio> SoundAudioJob::take() {
  std::lock_guard lock(mutex_);
  return std::exchange(result_, std::nullopt);
}
std::optional<double> sound_audio_time(const SoundAudioData& data, const SoundAudioIntent& intent,
                                     double seconds) noexcept {
  seconds -= intent.offset_seconds;
  const double length = std::min(intent.trim_end, data.duration) - intent.trim_start;
  if (!std::isfinite(seconds) || seconds < 0.0 || length <= 0.0) return {};
  if (intent.loop) seconds = std::fmod(seconds, length);
  return seconds < length ? std::optional<double>{intent.trim_start + seconds} : std::nullopt;
}
SoundSpectrumFrame sound_spectrum_at(const SoundAudioData& data, double seconds, SoundAudioChannel channel) noexcept {
  SoundSpectrumFrame result;
  if (channel > SoundAudioChannel::difference || (data.channels != 2 && channel == SoundAudioChannel::difference)) return result;
  const auto& frames = data.channels == 2 && channel != SoundAudioChannel::combined ?
      data.stereo[static_cast<std::size_t>(channel) - 1] : data.spectra;
  if (frames.empty() || !data.hop_samples || !std::isfinite(seconds)) return result;
  const double position = std::clamp(seconds * data.sample_rate / data.hop_samples,
      0.0, double(frames.size() - 1));
  const auto index = std::size_t(position), next = std::min(index + 1, frames.size() - 1);
  for (std::size_t i = 0; i < kSoundSpectrumCells; ++i) {
    result.power[i] = std::lerp(frames[index].power[i], frames[next].power[i], float(position - index));
    result.peak[i] = std::lerp(frames[index].peak[i], frames[next].peak[i], float(position - index));
    result.peak_hz[i] = position - index < .5 ? frames[index].peak_hz[i] : frames[next].peak_hz[i];
  }
  return result;
}
double sound_band_amplitude(const SoundAudioData& data, const SoundBandIntent& intent, double seconds) noexcept {
  auto spectrum = sound_spectrum_at(data, seconds, intent.channel);
  if (intent.response == SoundAudioResponse::transient) {
    const auto previous = seconds < double(data.hop_samples) / data.sample_rate ? SoundSpectrumFrame{} :
        sound_spectrum_at(data, seconds - double(data.hop_samples) / data.sample_rate, intent.channel);
    for (std::size_t i = 0; i < kSoundSpectrumCells; ++i) {
      const auto flux = std::max(0.0F, std::sqrt(spectrum.power[i]) - std::sqrt(previous.power[i]));
      spectrum.power[i] = flux * flux;
    }
  }
  return sound_band_amplitude(data, intent, spectrum);
}
double sound_band_amplitude(const SoundAudioData& data, const SoundBandIntent& intent,
                             const SoundSpectrumFrame& spectrum) noexcept {
  if (intent.response >= SoundAudioResponse::pitch) {
    const auto features = sound_band_features(data, intent, spectrum);
    switch (intent.response) {
      case SoundAudioResponse::pitch: {
        const double low = std::max(1.0, intent.low_hz), high = std::min(intent.high_hz, data.sample_rate * .5);
        if (features.confidence < intent.pitch_confidence || features.pitch_hz <= 0 || high <= low) return 0;
        return std::clamp(std::log(features.pitch_hz / low) / std::log(high / low), 0.0, 1.0);
      }
      case SoundAudioResponse::pitch_class: return features.confidence < intent.pitch_confidence ? 0 : features.chroma[static_cast<std::size_t>(intent.pitch_class)];
      case SoundAudioResponse::brightness: return features.brightness;
      case SoundAudioResponse::tonality: return features.tonality;
      case SoundAudioResponse::noise: return features.rms > 1e-8 ? 1 - features.tonality : 0;
      default: break;
    }
  }
  double power{}, peak{};
  const double low = intent.low_hz, high = std::min(intent.high_hz, data.sample_rate * 0.5);
  const double fade = (high - low) * intent.falloff;
  for (std::size_t i = 0; i < kSoundSpectrumCells; ++i) {
    const double width = data.edges[i + 1] - data.edges[i];
    const double begin = std::max(data.edges[i], low), end = std::min(data.edges[i + 1], high);
    const double overlap = end - begin;
    if (overlap <= 0.0 || width <= 0.0) continue;
    // Integral of the trapezoidal edge weight, including partially covered cells.
    const auto integral = [low, high, fade](double x) {
      if (fade <= 0.0) return x - low;
      if (x < low + fade) return (x - low) * (x - low) / (2.0 * fade);
      if (x > high - fade) return high - low - fade - (high - x) * (high - x) / (2.0 * fade);
      return x - low - fade * 0.5;
    };
    const auto weight = (integral(end) - integral(begin)) / overlap;
    power += spectrum.power[i] * (overlap / width) * weight * weight;
    peak = std::max(peak, double(spectrum.peak[i]) * weight);
  }
  return intent.response == SoundAudioResponse::spectral_peak ? peak : std::sqrt(std::max(0.0, power));
}
SoundBandFeatures sound_band_features(const SoundAudioData& data, const SoundBandIntent& intent,
                                     const SoundSpectrumFrame& spectrum) noexcept {
  SoundBandFeatures result;
  double power{}, centroid{}, log_density{}, extent{}, pitch_peak{};
  const double low = intent.low_hz, high = std::min(intent.high_hz, data.sample_rate * .5);
  const double fade = (high - low) * intent.falloff;
  const auto integral = [low, high, fade](double x) {
    if (fade <= 0) return x - low;
    if (x < low + fade) return (x - low) * (x - low) / (2 * fade);
    if (x > high - fade) return high - low - fade - (high - x) * (high - x) / (2 * fade);
    return x - low - fade * .5;
  };
  for (std::size_t i = 0; i < kSoundSpectrumCells; ++i) {
    const auto width = data.edges[i + 1] - data.edges[i];
    const auto begin = std::max(data.edges[i], low), end = std::min(data.edges[i + 1], high);
    const auto overlap = end - begin;
    if (overlap <= 0 || width <= 0) continue;
    const auto weight = (integral(end) - integral(begin)) / overlap;
    const auto energy = spectrum.power[i] * (overlap / width) * weight * weight;
    power += energy;
    const auto hz = spectrum.peak_hz[i] > 0 ? std::clamp(double(spectrum.peak_hz[i]), begin, end) : 0.0;
    centroid += hz * energy;
    const auto peak = double(spectrum.peak[i]) * weight;
    result.peak = std::max(result.peak, peak);
    if (hz > 0 && peak > pitch_peak) { pitch_peak = peak; result.pitch_hz = hz; }
    log_density += overlap * std::log(std::max(1e-20, energy / overlap)); extent += overlap;
    if (hz > 0) {
      const auto note = static_cast<int>(std::lround(69 + 12 * std::log2(hz / 440.0)));
      result.chroma[static_cast<std::size_t>((note % 12 + 12) % 12)] += energy;
    }
  }
  result.rms = std::sqrt(std::max(0.0, power));
  if (power <= 1e-16 || extent <= 0) return {};
  result.confidence = std::clamp(pitch_peak * pitch_peak * .5 / power, 0.0, 1.0);
  result.brightness = std::clamp((centroid / power - low) / (high - low), 0.0, 1.0);
  result.tonality = 1 - std::clamp(std::exp(log_density / extent) / (power / extent), 0.0, 1.0);
  for (auto& value : result.chroma) value /= power;
  return result;
}
} // namespace vecto::core
