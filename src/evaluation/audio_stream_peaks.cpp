#include "vecto/core/audio_stream.hpp"
#include "vecto/core/sound_audio.hpp"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <limits>
#include <cmath>
#include <thread>

namespace vecto::core {
struct AudioStreamPeakWorker::Impl {
  std::mutex mutex;
  std::condition_variable_any wake;
  std::deque<std::weak_ptr<const SoundAudioData>> pending;
  std::jthread worker;
  Impl() : worker([this](std::stop_token stop) { run(stop); }) {}
  ~Impl() { worker.request_stop(); wake.notify_all(); }
  void run(std::stop_token stop) {
    while (!stop.stop_requested()) {
      std::weak_ptr<const SoundAudioData> owner;
      {
        std::unique_lock lock(mutex);
        if (!wake.wait(lock, stop, [&] { return !pending.empty(); })) return;
        owner = pending.front(); pending.pop_front();
      }
      try {
        auto data = owner.lock();
        if (!data || !data->stream) continue;
        const auto source = data->stream;
        auto peaks = std::make_shared<SoundAudioData>();
        peaks->sample_rate = data->sample_rate; peaks->channels = data->channels; peaks->duration = data->duration;
        const auto frames = std::uint64_t(std::ceil(data->duration * data->sample_rate));
        // <= 16384 leaves + pyramid + overview: < 280 KiB, independent of length.
        peaks->peak_frames = std::max<std::uint64_t>(kSoundPeakFrames, (frames + 16383) / 16384);
        peaks->peaks.emplace_back(std::size_t((frames + peaks->peak_frames - 1) / peaks->peak_frames),
            SoundWaveformBucket{std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()});
        data.reset();
        auto reader = source->open();
        std::vector<float> samples(std::size_t(peaks->sample_rate) * peaks->channels);
        for (std::uint64_t first = 0; first < frames && !stop.stop_requested() && !owner.expired();) {
          const auto count = std::min<std::uint64_t>(peaks->sample_rate, frames - first);
          reader->read(static_cast<std::int64_t>(first), std::span(samples).first(std::size_t(count) * peaks->channels), stop);
          for (std::size_t i = 0; i < count; ++i) {
            auto& bucket = peaks->peaks.front()[(first + i) / peaks->peak_frames];
            for (unsigned c = 0; c < peaks->channels; ++c) {
              const auto value = std::clamp(samples[i * peaks->channels + c], -1.f, 1.f);
              bucket.minimum = std::min(bucket.minimum, value); bucket.maximum = std::max(bucket.maximum, value);
            }
          }
          first += count;
        }
        if (stop.stop_requested() || owner.expired()) continue;
        while (peaks->peaks.back().size() > 1) {
          const auto& fine = peaks->peaks.back();
          std::vector<SoundWaveformBucket> coarse((fine.size() + 1) / 2);
          for (std::size_t i = 0; i < coarse.size(); ++i) {
            coarse[i] = fine[2 * i];
            if (2 * i + 1 < fine.size()) {
              coarse[i].minimum = std::min(coarse[i].minimum, fine[2 * i + 1].minimum);
              coarse[i].maximum = std::max(coarse[i].maximum, fine[2 * i + 1].maximum);
            }
          }
          peaks->peaks.push_back(std::move(coarse));
        }
        source->publish_peaks(std::move(peaks));
      } catch (const std::exception&) {
        // Playback owns its independent reader and reports decode errors there.
        // A failed overview remains absent, never a misleading silent waveform.
      }
    }
  }
};
AudioStreamPeakWorker::AudioStreamPeakWorker() : impl_(std::make_unique<Impl>()) {}
AudioStreamPeakWorker::~AudioStreamPeakWorker() = default;
void AudioStreamPeakWorker::enqueue(const std::shared_ptr<const SoundAudioData>& data) {
  std::lock_guard lock(impl_->mutex);
  std::erase_if(impl_->pending, [](const auto& weak) { return weak.expired(); });
  if (impl_->pending.size() < 1024) impl_->pending.push_back(data);
  impl_->wake.notify_one();
}
} // namespace vecto::core
