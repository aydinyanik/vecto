#pragma once
#include "vecto/core/audio_clip_level.hpp"
#include <span>

namespace vecto::core {
struct ImageIntent;
struct SoundAudioData;
class AudioWaveformGain;
inline constexpr std::size_t kAudioWaveformSampleLimit = 65536;
// Shared curve/timeline interpretation of source peaks and sparse Gain controls.
// Borrows the immutable document; no source PCM access or clip-length allocation.
class AudioWaveformLevels final {
 public:
  AudioWaveformLevels(const Document&, const ImageIntent&, double start, double end, double fps,
      std::span<const double> centers, std::stop_token);
  ~AudioWaveformLevels();
  [[nodiscard]] bool pending() const noexcept;
  [[nodiscard]] AudioClipLevelSample sample(double first, double last, double center);
 private:
  const Document& document_;
  const ImageIntent& image_;
  double start_{}, end_{}, fps_{};
  std::shared_ptr<const SoundAudioData> peaks_;
  std::unique_ptr<AudioWaveformGain> gain_;
};
}
