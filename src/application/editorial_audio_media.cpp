#include "vecto/application/video_media.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/audio_stream.hpp"
#include "recording_input_io.hpp"
#include "editorial_audio_decoder.hpp"
#include <mutex>
#include <unordered_map>

namespace vecto::application {
namespace {
// The existing weak media cache also owns one cancellable peak worker. Sources
// never each spawn a thread, and expired sources cancel their pending peak pass.
struct Cache {
  std::mutex mutex;
  std::unordered_map<std::string, std::weak_ptr<const core::SoundAudioData>> sources;
  core::AudioStreamPeakWorker peaks;
  std::shared_ptr<const core::SoundAudioData> find(const std::string& key) {
    std::lock_guard lock(mutex);
    const auto found = sources.find(key);
    return found == sources.end() ? nullptr : found->second.lock();
  }
  void publish(const std::string& key, const std::shared_ptr<const core::SoundAudioData>& data) {
    std::lock_guard lock(mutex);
    std::erase_if(sources, [](const auto& entry) { return entry.second.expired(); });
    if (sources.size() < 1024) { sources[key] = data; peaks.enqueue(data); }
  }
} cache;
}
void prepare_video_audio(core::ImageIntent& image, std::stop_token stop, bool defer) {
  if (!image.video) return;
  image.audio_source.reset(); image.audio_pending = false; image.audio_error.clear();
  image.video->has_audio = false;
  if (!image.video->embedded_audio) return;
  try {
    const auto path = std::filesystem::path(std::u8string(image.locator.begin(), image.locator.end()));
    const auto stamp = std::filesystem::last_write_time(path);
    const auto key = "video:" + image.digest + ':' + image.locator;
    image.audio_source = cache.find(key);
    if (image.audio_source) image.video->has_audio = true;
    else {
      auto source = open_editorial_audio_stream(path, true, &image.video->has_audio, stop);
      if (!defer && source) { image.audio_source = std::move(source); cache.publish(key, image.audio_source); }
    }
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    if (stamp != std::filesystem::last_write_time(path)) throw std::runtime_error("Video source changed during audio preparation");
    image.audio_pending = defer && image.video->has_audio && !image.audio_source;
  } catch (const std::exception& error) {
    if (stop.stop_requested()) throw;
    image.audio_source.reset(); image.audio_error = std::string("Video sound unavailable — ") + error.what();
  }
  if (image.video->has_audio && !image.video->editorial) image.video->editorial.emplace();
}
core::ImageIntent open_editorial_audio(const core::ImageIntent& intent, std::stop_token stop) {
  auto result = intent;
  if (!result.video) {
    result.asset = core::make_uuid_v7(); result.width = result.height = 1;
    result.video.emplace(); result.video->editorial.emplace(); result.video->editorial->audio = true;
    result.video->frames_per_second = result.video->editorial->origin.rate;
  }
  if (!core::is_editorial_audio(result)) throw std::runtime_error("Expected an editorial audio clip");
  const auto path = std::filesystem::path(std::u8string(intent.locator.begin(), intent.locator.end()));
  const auto stamp = std::filesystem::last_write_time(path);
  result.audio_source.reset(); result.audio_pending = false; result.audio_error.clear();
  result.digest = recording_digest(path, stop);
  // A streamed source retains a locator, unlike the former self-contained PCM.
  // Identical bytes at another path must not inherit a stale/deleted locator.
  const auto key = result.digest + ':' + result.locator;
  result.audio_source = cache.find(key);
  if (!result.audio_source) {
    result.audio_source = open_editorial_audio_stream(path, false, nullptr, stop);
    cache.publish(key, result.audio_source);
  }
  if (stop.stop_requested()) throw std::runtime_error("Cancelled");
  if (stamp != std::filesystem::last_write_time(path)) throw std::runtime_error("Audio source changed during preparation");
  result.video->duration_seconds = result.audio_source->duration;
  result.video->editorial->missing_reference = false;
  result.video_source.reset(); result.recording_source.reset();
  result.interpretation = "Editorial audio: streamed native-rate float PCM; mono duplicates to stereo; 48 kHz stereo output";
  if (!core::valid_image(result)) throw std::runtime_error("Audio source does not cover the edited source range");
  return result;
}
} // namespace vecto::application
