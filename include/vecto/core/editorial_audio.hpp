#pragma once
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/audio_output_status.hpp"
#include <memory>
#include <span>
#include <stop_token>
#include <string>

namespace vecto::core {
class Document;
class AudioStreamCache;
class EditorialAudioPlayback;
struct AudioFxSelection;
struct EditorialAudioStreamStatus final {
  bool ready{};
  std::uint64_t underruns{}, buffered_frames{};
  std::size_t resident_bytes{};
  std::string error;
  std::uint64_t generation{}, pending_generation{}, transitions{};
  std::uint64_t preroll_frames{}, state_handoffs{}; // Newest producer generation.
};
struct EditorialAudioPreparation final {
  std::size_t prepared_clips{}, reused_clips{}, control_bytes{};
  double start_seconds{}, ahead_seconds{};
};
struct EditorialAudioTailRange final {
  Uuid owner;
  double start_seconds{}, end_seconds{};
};
// Immutable compiled references/envelopes. Both the device and final export use
// this exact stereo PCM mixer, on a worker. A persistent cache avoids reopening
// source readers between blocks. Only EditorialAudioCursor::render is realtime.
class EditorialAudioMix final {
 public:
  void render(double scene_seconds, std::span<float> stereo, std::uint32_t rate) const;
  void render(double scene_seconds, std::span<float> stereo, std::uint32_t rate,
              AudioStreamCache&, std::stop_token = {}) const;
  [[nodiscard]] bool streamed() const noexcept;
  [[nodiscard]] bool stateful() const noexcept;
  [[nodiscard]] bool has_clips() const noexcept;
  [[nodiscard]] bool complete() const noexcept;
  [[nodiscard]] EditorialAudioPreparation preparation() const noexcept;
  // Potential half-open ranges in each clip's owning-artboard presentation clock.
  // Gates and composition/transport loop boundaries can shorten audible tails.
  [[nodiscard]] std::vector<EditorialAudioTailRange> tail_ranges() const;
  // Most recent worker-rendered raw block, before Makeup/Mix; positive dB.
  // Clip/tag/effect identity disambiguates linked chains. Atomic load, no locks.
  // Worker buffering can lead the audible playhead. Missing/bypassed = zero.
  [[nodiscard]] double compressor_gain_reduction(const AudioFxSelection&) const noexcept;
  // Gate attenuation in dB (nonnegative), using the same worker atomic snapshot.
  [[nodiscard]] double gate_gain_reduction(const AudioFxSelection&) const noexcept;
  // Worker-only live parameter handoff. Returns false for changed source/timing.
  [[nodiscard]] bool carry_state(const EditorialAudioMix& previous, const AudioStreamCache& source,
      AudioStreamCache& destination, double seconds) const;
 private:
  void render_impl(double, std::span<float>, std::uint32_t, AudioStreamCache*, std::stop_token) const;
  struct Impl;
  std::shared_ptr<const Impl> impl_;
  friend std::shared_ptr<const EditorialAudioMix> compile_editorial_audio(const Document&, const Uuid&, std::stop_token);
  friend std::shared_ptr<const EditorialAudioMix> prepare_editorial_audio(const Document&, const Uuid&, double,
      std::shared_ptr<const EditorialAudioMix>, std::stop_token);
};
[[nodiscard]] std::shared_ptr<const EditorialAudioMix> compile_editorial_audio(const Document&, const Uuid&, std::stop_token = {});
// Live-edit entry point: synchronously prepares 0.5 s of 48 kHz control blocks
// at the playhead. Call before SoundAudioOutput::follow, outside its device lock.
// Reuses unchanged clip dependencies; the worker prepares subsequent PCM/history.
[[nodiscard]] std::shared_ptr<const EditorialAudioMix> prepare_editorial_audio(const Document&, const Uuid&,
    double scene_seconds, std::shared_ptr<const EditorialAudioMix> previous = {}, std::stop_token = {});
// Conservative reuse check for compiled audio, including runtime source readiness.
// Graph-driven controls retain whole-document invalidation for their dependencies.
[[nodiscard]] bool editorial_audio_inputs_match(const Document& prepared, const Document& current);

// Transient, sample-clock-based transport. The adapter serializes follow/render.
class EditorialAudioCursor final {
 public:
  EditorialAudioCursor();
  ~EditorialAudioCursor();
  void follow(std::shared_ptr<const EditorialAudioMix>, double scene_seconds, bool playing);
  void clear() noexcept;
  // While paused, plays [scene_seconds, scene_seconds + length) once (frame or range audition).
  void audition(double scene_seconds, double length) noexcept;
  void render(std::span<float> stereo, std::uint32_t rate) noexcept;
  // Non-realtime query for the existing status area (preparing/error/underruns).
  [[nodiscard]] EditorialAudioStreamStatus stream_status() const;
  // Non-realtime, like stream_status: caller serializes against render/follow.
  [[nodiscard]] AudioOutputStatus output_status() const noexcept;
  [[nodiscard]] double compressor_gain_reduction(const AudioFxSelection&) const noexcept;
  [[nodiscard]] double gate_gain_reduction(const AudioFxSelection&) const noexcept;
 private:
  std::unique_ptr<EditorialAudioPlayback> streaming_;
  std::shared_ptr<const EditorialAudioMix> mix_;
  std::shared_ptr<const EditorialAudioMix> previous_mix_;
  std::uint32_t transition_left_{};
  double origin_{}, last_time_{}, scrub_left_{};
  std::uint64_t sample_clock_{};
  std::uint32_t rate_{48000};
  bool playing_{}, initialized_{};
};
} // namespace vecto::core
