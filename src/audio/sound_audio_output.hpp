#pragma once
#include "vecto/core/sound_audio_preview.hpp"
#include "vecto/core/editorial_audio.hpp"

namespace vecto::audio {
// A low-level desktop device boundary; transport and PCM stay application-owned.
class SoundAudioOutput final {
 public:
  SoundAudioOutput();
  ~SoundAudioOutput();
  SoundAudioOutput(const SoundAudioOutput&) = delete;
  SoundAudioOutput& operator=(const SoundAudioOutput&) = delete;
  [[nodiscard]] bool start(std::string& error);
  void follow(std::shared_ptr<const core::SoundAudioData>, const core::SoundAudioIntent&,
               double seconds, bool playing);
  void follow(std::shared_ptr<const core::EditorialAudioMix>, double seconds, bool playing);
  // Plays [seconds, seconds + length) of the followed source once while paused.
  void audition(double seconds, double length);
  void stop();
  [[nodiscard]] core::EditorialAudioStreamStatus stream_status() const;
  // Final-mix meter (limiter ceiling hits, clamps, peaks); non-realtime.
  [[nodiscard]] core::AudioOutputStatus output_status() const;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::audio
