#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>
#include "sound_audio_output.hpp"
#include <mutex>
#include <utility>
#include <atomic>
#include <array>
#include <algorithm>

namespace vecto::audio {
struct SoundAudioOutput::Impl final {
  ma_device device{};
  std::mutex mutex;
  core::SoundPreviewCursor cursor;
  core::EditorialAudioCursor editorial;
  bool initialized{}, started{}, editorial_mode{};
  std::array<float, 2> last{}, fade_origin{};
  unsigned fade{};
  bool interrupted{};
  std::atomic_uint64_t contention_underruns{};
  static void render(ma_device* device, void* output, const void*, ma_uint32 frames) {
    auto& self = *static_cast<Impl*>(device->pUserData);
    const std::span<float> samples{static_cast<float*>(output), std::size_t(frames) * 2};
    // Transport publication may briefly own the mutex, but the device never waits.
    std::unique_lock lock(self.mutex, std::try_to_lock);
    const auto fade_frames = std::max(1u, device->sampleRate / 200);
    if (!lock.owns_lock()) {
      if (!self.interrupted) {
        self.interrupted = true; self.fade = fade_frames; self.fade_origin = self.last;
        self.contention_underruns.fetch_add(1);
      }
      for (std::size_t i = 0; i < frames; ++i) {
        for (unsigned c = 0; c < 2; ++c) {
          self.last[c] = self.fade ? self.fade_origin[c] * float(self.fade - 1) / fade_frames : 0.f;
          samples[i * 2 + c] = self.last[c];
        }
        if (self.fade) --self.fade;
      }
      return;
    }
    if (self.interrupted) { self.interrupted = false; self.fade = fade_frames; self.fade_origin = self.last; }
    if (self.editorial_mode) self.editorial.render(samples, device->sampleRate);
    else self.cursor.render(samples, device->sampleRate);
    for (std::size_t i = 0; i < frames; ++i) {
      for (unsigned c = 0; c < 2; ++c) {
        if (self.fade) samples[i * 2 + c] = self.fade_origin[c] +
            (samples[i * 2 + c] - self.fade_origin[c]) * (1.f - float(self.fade) / fade_frames);
        self.last[c] = samples[i * 2 + c];
      }
      if (self.fade) --self.fade;
    }
  }
};
SoundAudioOutput::SoundAudioOutput() : impl_(std::make_unique<Impl>()) {}
SoundAudioOutput::~SoundAudioOutput() {
  if (impl_->initialized) ma_device_uninit(&impl_->device);
}
bool SoundAudioOutput::start(std::string& error) {
  if (!impl_->initialized) {
    auto config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32; config.playback.channels = 2;
    config.sampleRate = 48000; config.periodSizeInMilliseconds = 10;
    config.dataCallback = Impl::render; config.pUserData = impl_.get();
    const auto result = ma_device_init(nullptr, &config, &impl_->device);
    if (result != MA_SUCCESS) { error = std::string("Audio preview device unavailable: ") + ma_result_description(result); return false; }
    impl_->initialized = true;
  }
  if (!impl_->started) {
    const auto result = ma_device_start(&impl_->device);
    if (result != MA_SUCCESS) { error = std::string("Cannot start audio preview: ") + ma_result_description(result); return false; }
    impl_->started = true;
  }
  error.clear(); return true;
}
void SoundAudioOutput::follow(std::shared_ptr<const core::SoundAudioData> data,
                              const core::SoundAudioIntent& intent, double seconds, bool playing) {
  std::lock_guard lock(impl_->mutex);
  impl_->editorial_mode = false;
  impl_->cursor.follow(std::move(data), intent, seconds, playing);
}
void SoundAudioOutput::follow(std::shared_ptr<const core::EditorialAudioMix> mix, double seconds, bool playing) {
  std::lock_guard lock(impl_->mutex);
  impl_->editorial_mode = true;
  impl_->editorial.follow(std::move(mix), seconds, playing);
}
void SoundAudioOutput::audition(double seconds, double length) {
  std::lock_guard lock(impl_->mutex);
  if (impl_->editorial_mode) impl_->editorial.audition(seconds, length);
  else impl_->cursor.audition(seconds, length);
}
void SoundAudioOutput::stop() {
  { std::lock_guard lock(impl_->mutex); impl_->cursor.clear(); impl_->editorial.clear(); }
  if (impl_->started) { ma_device_stop(&impl_->device); impl_->started = false; }
}
core::EditorialAudioStreamStatus SoundAudioOutput::stream_status() const {
  std::lock_guard lock(impl_->mutex);
  auto status = impl_->editorial.stream_status();
  status.underruns += impl_->contention_underruns.load();
  return status;
}
core::AudioOutputStatus SoundAudioOutput::output_status() const {
  std::lock_guard lock(impl_->mutex);
  return impl_->editorial.output_status();
}
} // namespace vecto::audio
