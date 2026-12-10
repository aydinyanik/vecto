#pragma once
#include "vecto/core/sound_effector.hpp"
#include "vecto/core/sound_beat_analysis.hpp"
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string_view>
#include <thread>

namespace vecto::core {
class AudioStreamSource;
inline constexpr std::size_t kSoundSpectrumCells = 128;
inline constexpr std::size_t kSoundAudioDataLimit = 160ULL * 1024 * 1024;
inline constexpr std::size_t kSoundAudioCacheLimit = 2 * kSoundAudioDataLimit;
struct SoundSpectrumFrame final {
  std::array<float, kSoundSpectrumCells> power{}, peak{}, peak_hz{};
};
struct SoundWaveformBucket final { float minimum{}, maximum{}; };
// Peak pyramid level 0 holds one bucket per this many source frames; each
// further level halves the bucket count.
inline constexpr std::uint32_t kSoundPeakFrames = 256;
// Immutable, disposable analysis and original encoded PCM for preview.
struct SoundAudioData final {
  std::uint32_t sample_rate{}, channels{}, hop_samples{};
  std::uint16_t pcm_format{}, pcm_bits{};
  double duration{};
  std::array<double, kSoundSpectrumCells + 1> edges{};
  std::vector<SoundSpectrumFrame> spectra;
  // Stereo only: left, right and normalized (L-R)/2. Mono aliases combined except difference = silence.
  std::array<std::vector<SoundSpectrumFrame>, 3> stereo;
  // Per-cell temporal maxima: a conservative full-source normalization reference.
  std::array<SoundSpectrumFrame, 4> reference;
  std::vector<SoundWaveformBucket> waveform;
  // Min/max over all channels for frame-accurate timeline waveforms at any zoom.
  std::vector<std::vector<SoundWaveformBucket>> peaks;
  std::uint64_t peak_frames{kSoundPeakFrames};
  std::vector<std::uint8_t> pcm;
  // Editorial clips stream; Sound Field analysis retains its independent WAV data.
  std::shared_ptr<const AudioStreamSource> stream;
  SoundBeatAnalysis beat_analysis;
  [[nodiscard]] std::size_t bytes() const noexcept {
    return sizeof(*this) + (spectra.size() + stereo[0].size() + stereo[1].size() + stereo[2].size()) * sizeof(SoundSpectrumFrame) +
        waveform.size() * sizeof(SoundWaveformBucket) + peak_bytes() + pcm.size() + beat_analysis.beats.size() * sizeof(double);
  }
  [[nodiscard]] std::size_t peak_bytes() const noexcept {
    std::size_t total{};
    for (const auto& level : peaks) total += level.size() * sizeof(SoundWaveformBucket);
    return total;
  }
};
struct PreparedSoundAudio final {
  SoundAudioSource source;
  std::shared_ptr<const SoundAudioData> data;
  std::string error;
  bool cancelled{};
};
using SoundAudioResolver = std::function<std::shared_ptr<const SoundAudioData>(const SoundAudioSource&)>;
[[nodiscard]] inline std::string sound_audio_key(const SoundAudioSource& source) {
  return source.locator + '\n' + source.fingerprint;
}
// Throws an actionable format/limit error; cancellation is checked throughout.
[[nodiscard]] std::shared_ptr<const SoundAudioData> analyze_sound_wav(
    std::span<const std::uint8_t>, std::stop_token = {});
[[nodiscard]] PreparedSoundAudio prepare_sound_audio(SoundAudioSource, bool accept_changes,
                                                    std::stop_token = {});
// Same accepted identity as preparation, without decoding or analyzing the WAV.
[[nodiscard]] std::string sound_audio_fingerprint(std::string_view locator, std::stop_token = {});
// Fills `peaks` from the PCM; cancellation is checked throughout.
void build_sound_peaks(SoundAudioData&, std::stop_token = {});
// Source signal extremes over [start, end) seconds, read from the coarsest
// pyramid level that keeps the bounds within a few percent; empty outside the source.
[[nodiscard]] std::optional<SoundWaveformBucket> sound_peak_range(const SoundAudioData&, double start, double end) noexcept;
[[nodiscard]] std::optional<double> sound_audio_time(const SoundAudioData&, const SoundAudioIntent&,
                                                    double scene_seconds) noexcept;
[[nodiscard]] SoundSpectrumFrame sound_spectrum_at(const SoundAudioData&, double seconds,
                                                 SoundAudioChannel = SoundAudioChannel::combined) noexcept;
[[nodiscard]] double sound_band_amplitude(const SoundAudioData&, const SoundBandIntent&,
                                         double seconds) noexcept;
[[nodiscard]] double sound_band_amplitude(const SoundAudioData&, const SoundBandIntent&,
                                         const SoundSpectrumFrame&) noexcept;
struct SoundBandFeatures final {
  double rms{}, peak{}, pitch_hz{}, confidence{}, brightness{}, tonality{};
  std::array<double, 12> chroma{};
};
[[nodiscard]] SoundBandFeatures sound_band_features(const SoundAudioData&, const SoundBandIntent&,
                                                   const SoundSpectrumFrame&) noexcept;
// A single bounded worker; the application checks identity/revision before publication.
class SoundAudioJob final {
 public:
  void start(SoundAudioSource, bool accept_changes);
  void cancel() { worker_.request_stop(); }
  [[nodiscard]] std::optional<PreparedSoundAudio> take();
 private:
  std::mutex mutex_;
  std::optional<PreparedSoundAudio> result_;
  std::jthread worker_;
};
} // namespace vecto::core
