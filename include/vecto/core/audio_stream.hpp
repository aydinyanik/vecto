#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>
#include "vecto/core/audio_output_status.hpp"

namespace vecto::core {
struct SoundAudioData;
struct AudioFxVoiceState;
class AudioOutputProcessor;
// Worker-only native-rate interleaved float reader. Positions are source frames,
// including any silence between picture origin and the first audio timestamp.
class AudioStreamReader {
 public:
  virtual ~AudioStreamReader() = default;
  virtual void read(std::int64_t first, std::span<float>, std::stop_token) = 0;
};
class AudioStreamSource {
 public:
  virtual ~AudioStreamSource() = default;
  [[nodiscard]] virtual std::unique_ptr<AudioStreamReader> open() const = 0;
  [[nodiscard]] std::shared_ptr<const SoundAudioData> peaks() const noexcept;
  void publish_peaks(std::shared_ptr<const SoundAudioData>) const noexcept;
 private:
  mutable std::atomic<std::shared_ptr<const SoundAudioData>> peaks_;
};
// One second of source PCM per admitted voice, at most 32 readers. Owned by a
// render session, never by authored state or the device callback.
class AudioStreamCache final {
 public:
  AudioStreamCache();
  ~AudioStreamCache();
  void begin_block() noexcept;
  void begin_voice(const void* identity) noexcept;
  [[nodiscard]] std::array<float, 2> sample(const SoundAudioData&, double, std::stop_token);
  [[nodiscard]] std::size_t bytes() const noexcept;
  [[nodiscard]] AudioOutputStatus output_status() const noexcept;
  // Worker-only immutable handoff; excludes decoders and mutable Field samplers.
  // Returns null when this render session has no stateful effects.
  [[nodiscard]] std::unique_ptr<AudioStreamCache> snapshot() const;
  [[nodiscard]] bool covers(double seconds) const noexcept;
  [[nodiscard]] double continuation_seconds() const noexcept;
  [[nodiscard]] std::uint64_t preroll_frames() const noexcept;
 private:
  AudioFxVoiceState& fx_state(std::shared_ptr<const void> mix, const void* voice, std::size_t filters);
  AudioOutputProcessor& output_processor();
  const AudioFxVoiceState* find_fx_state(const void* voice) const;
  void carry_output(const AudioStreamCache&, std::shared_ptr<const void>);
  void record_preroll(std::uint64_t frames) noexcept;
  friend class EditorialAudioMix;
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
// One bounded, cancellable background peak pass, shared by the media cache.
class AudioStreamPeakWorker final {
 public:
  AudioStreamPeakWorker();
  ~AudioStreamPeakWorker();
  void enqueue(const std::shared_ptr<const SoundAudioData>&);
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::core
