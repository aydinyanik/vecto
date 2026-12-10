#include "vecto/core/sound_audio.hpp"
#include "vecto/core/audio_stream.hpp"
#include "sound_pcm.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace vecto::core {
namespace {
SoundWaveformBucket merged(SoundWaveformBucket a, SoundWaveformBucket b) noexcept {
  return {std::min(a.minimum, b.minimum), std::max(a.maximum, b.maximum)};
}
}  // namespace

void build_sound_peaks(SoundAudioData& data, std::stop_token stop) {
  data.peaks.clear();
  data.peak_frames = kSoundPeakFrames;
  const std::size_t sample_bytes = data.pcm_bits / 8;
  const std::size_t stride = data.channels * sample_bytes;
  if (!stride || data.pcm.size() < stride) return;
  const std::size_t frames = data.pcm.size() / stride;
  std::vector<SoundWaveformBucket> level((frames + kSoundPeakFrames - 1) / kSoundPeakFrames,
      {std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()});
  for (std::size_t frame = 0; frame < frames; ++frame) {
    if ((frame & 65535) == 0 && stop.stop_requested()) throw std::runtime_error("Sound analysis cancelled");
    auto& bucket = level[frame / kSoundPeakFrames];
    for (std::size_t channel = 0; channel < data.channels; ++channel) {
      const auto sample = decode_sound_pcm(data.pcm, frame * stride + channel * sample_bytes, data.pcm_bits, data.pcm_format);
      const auto value = std::isfinite(sample) ? static_cast<float>(std::clamp(sample, -1.0, 1.0)) : 0.0f;
      bucket.minimum = std::min(bucket.minimum, value);
      bucket.maximum = std::max(bucket.maximum, value);
    }
  }
  data.peaks.push_back(std::move(level));
  while (data.peaks.back().size() > 1) {
    const auto& finer = data.peaks.back();
    std::vector<SoundWaveformBucket> coarser((finer.size() + 1) / 2);
    for (std::size_t i = 0; i < coarser.size(); ++i)
      coarser[i] = 2 * i + 1 < finer.size() ? merged(finer[2 * i], finer[2 * i + 1]) : finer[2 * i];
    data.peaks.push_back(std::move(coarser));
  }
}

std::optional<SoundWaveformBucket> sound_peak_range(const SoundAudioData& data, double start, double end) noexcept {
  if (data.stream) {
    const auto peaks = data.stream->peaks();
    return peaks ? sound_peak_range(*peaks, start, end) : std::nullopt;
  }
  if (data.peaks.empty() || !data.sample_rate || !std::isfinite(start) || !std::isfinite(end) || !(end > start))
    return std::nullopt;
  const double buckets = double(data.peaks[0].size());
  const double a = std::max(0.0, start * data.sample_rate / double(data.peak_frames));
  const double b = std::min(buckets, end * data.sample_rate / double(data.peak_frames));
  if (!(b > a)) return std::nullopt;
  const auto first = static_cast<std::size_t>(a);
  const auto last = std::max(first + 1, static_cast<std::size_t>(std::ceil(b)));
  // A coarser level covering at least 32 buckets overreaches by at most two of them.
  std::size_t level = 0;
  while (level + 1 < data.peaks.size() && ((last - 1) >> (level + 1)) - (first >> (level + 1)) + 1 >= 32) ++level;
  const auto& peaks = data.peaks[level];
  SoundWaveformBucket result = peaks[first >> level];
  for (std::size_t i = (first >> level) + 1; i <= ((last - 1) >> level) && i < peaks.size(); ++i)
    result = merged(result, peaks[i]);
  return result;
}
}  // namespace vecto::core
