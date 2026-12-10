#pragma once
#include "vecto/core/editorial_audio.hpp"
namespace vecto::core {
// Owns the worker and SPSC queue; destruction/join is outside the audio callback.
class EditorialAudioPlayback final {
 public:
  EditorialAudioPlayback();
  ~EditorialAudioPlayback();
  void follow(std::shared_ptr<const EditorialAudioMix>, double, bool);
  void clear() noexcept;
  void audition(double, double) noexcept;
  void render(std::span<float>, std::uint32_t) noexcept;
  [[nodiscard]] EditorialAudioStreamStatus status() const;
  [[nodiscard]] AudioOutputStatus output_status() const noexcept;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
