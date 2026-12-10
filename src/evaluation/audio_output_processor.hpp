#pragma once
#include "vecto/core/artboard_audio.hpp"
#include "vecto/core/audio_output_status.hpp"
#include <functional>
#include <memory>
#include <span>

namespace vecto::core {
struct AudioOutputControls final {
  ArtboardAudioOutput base;
  const AnimationTrack *limiter{}, *ceiling{}; // Borrowed from the immutable mix.
  double fps{24};
  [[nodiscard]] ArtboardAudioOutput at(double seconds) const noexcept;
};
// Worker/export only. Bounded canonical pages make seeks, arbitrary partitions
// and live generations independent of callback boundaries. No document traversal.
class AudioOutputProcessor final {
 public:
  AudioOutputProcessor();
  ~AudioOutputProcessor();
  [[nodiscard]] std::unique_ptr<AudioOutputProcessor> snapshot(std::shared_ptr<const void> identity) const;
  [[nodiscard]] bool covers(double seconds) const noexcept;
  [[nodiscard]] double continuation_seconds() const noexcept;
  using Render = std::function<void(double, std::span<float>)>;
  void render(std::shared_ptr<const void> identity, const AudioOutputControls&, double seconds,
      std::span<float>, std::uint32_t rate, const Render&);
  [[nodiscard]] AudioOutputStatus status() const noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::core
