#pragma once
#include "vecto/core/sound_audio.hpp"

namespace vecto::core {
// Source-rate interpolation of the original, unfiltered WAV. Mono duplicates to stereo.
[[nodiscard]] std::array<float, 2> sound_pcm_at(const SoundAudioData&, double seconds) noexcept;

// Transient transport state, owned by the desktop audio adapter, never the document.
// The adapter serializes follow/render calls; render performs no allocation or I/O.
class SoundPreviewCursor final {
 public:
  void follow(std::shared_ptr<const SoundAudioData>, const SoundAudioIntent&,
              double scene_seconds, bool playing);
  void clear() noexcept;
  // While paused, plays [scene_seconds, scene_seconds + length) once (frame or range audition).
  void audition(double scene_seconds, double length) noexcept;
  void render(std::span<float> stereo, std::uint32_t output_rate) noexcept;
  [[nodiscard]] bool audible() const noexcept { return data_ && (playing_ || scrub_left_ > 0.0); }
 private:
  std::shared_ptr<const SoundAudioData> data_;
  double offset_{}, cursor_{}, last_time_{}, scrub_left_{}, attack_{};
  double trim_start_{}, trim_end_{600.0};
  bool loop_{}, playing_{}, initialized_{};
};
} // namespace vecto::core
