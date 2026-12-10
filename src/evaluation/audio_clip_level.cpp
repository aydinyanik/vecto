#include "vecto/core/audio_clip_level.hpp"
#include "audio_fx_tail.hpp"
#include "audio_waveform_levels.hpp"
#include "editorial_audio_graph.hpp"
#include "vecto/core/audio_stream.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/video_time_map.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <optional>
#include <span>
#include <stdexcept>
#include <thread>

namespace vecto::core {
AudioClipLevelEnvelope audio_clip_level_envelope(const Document& d, const Uuid& clip,
    double first, double last, std::size_t count, std::stop_token stop) {
  const auto cancelled = [] { return AudioClipLevelEnvelope{{}, false, false, "Audio level query cancelled"}; };
  if (stop.stop_requested()) return cancelled();
  const auto* image = d.raster.find_image(clip);
  const auto* board = d.owning_artboard(clip);
  if (!image || !image->video || !board) {
    return {{}, false, false, "Audio FX clip is unavailable"};
  }
  if (!std::isfinite(first) || !std::isfinite(last) || !(last > first) || !std::isfinite(last - first)) {
    return {{}, false, false, "Audio level query requires a finite increasing presentation interval"};
  }
  const auto start = image->video->start_seconds, end = video_clip_end(d, *image), fps = board->timeline.fps;
  if (!(end > start) || !std::isfinite(end) || !(fps > 0.)) {
    return {{}, false, false, "Audio FX clip has no usable presentation span"};
  }
  AudioClipLevelEnvelope result;
  result.clip_end_seconds = end;
  result.tail_seconds = audio_fx_tail_seconds(compile_audio_fx(d, clip), end * fps, 48000);
  result.capped = count > kAudioWaveformSampleLimit;
  count = std::min(count, kAudioWaveformSampleLimit);
  if (!count) return result;
  if (result.capped) result.diagnostic = "Audio level sample cap reached";
  try {
    std::vector<double> centers;
    centers.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
      centers.push_back(std::lerp(first, last, (double(i) + .5) / double(count)));
    AudioWaveformLevels levels(d, *image, start, end, fps, centers, stop);
    result.peaks_pending = levels.pending();
    if (result.peaks_pending) {
      if (!result.diagnostic.empty()) result.diagnostic += "; ";
      result.diagnostic += "Audio waveform peaks pending";
    }
    result.samples.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      if (stop.stop_requested()) return cancelled();
      result.samples.push_back(levels.sample(std::lerp(first, last, double(i) / double(count)),
          std::lerp(first, last, double(i + 1) / double(count)), centers[i]));
    }
  } catch (const std::runtime_error& error) {
    if (stop.stop_requested()) return cancelled();
    result.samples.clear(); result.diagnostic = error.what();
  }
  return result;
}
namespace {
std::shared_ptr<const SoundAudioData> published_peaks(const Document& d, const Uuid& clip) {
  const auto* image = d.raster.find_image(clip);
  const auto data = image ? image->audio_source : nullptr;
  return data && data->stream ? data->stream->peaks() : data;
}
// A graph writing Clip Gain makes a miss evaluate the scene graphs once per column frame.
bool graph_writes_gain(const Document& d, const Uuid& clip) {
  if (!d.has_node_graphs()) return false;
  const editorial_audio_detail::GraphControlTarget target{clip, "clip.gain"};
  return !editorial_audio_detail::graph_control_channels(d, std::span(&target, 1)).channels.empty();
}
struct Key final {
  std::unique_ptr<Document> document;  // Null: no usable entry.
  Uuid clip;
  double first{}, last{};
  std::size_t count{};
  std::shared_ptr<const SoundAudioData> peaks;
  [[nodiscard]] bool matches(const Document& d, const Uuid& c, double f, double l, std::size_t n,
                             const std::shared_ptr<const SoundAudioData>& p) const {
    return document && clip == c && first == f && last == l && count == n && peaks == p && *document == d;
  }
};
}  // namespace
struct AudioClipLevelEnvelopeCache::Impl final {
  Key entry;
  AudioClipLevelEnvelope result;
  struct Job final {
    Key key;
    std::future<AudioClipLevelEnvelope> result;
    std::jthread worker;  // Declared last: destroyed first, so it is cancelled and joined.
  };
  std::optional<Job> job;
};
AudioClipLevelEnvelopeCache::AudioClipLevelEnvelopeCache() : impl_(std::make_unique<Impl>()) {}
AudioClipLevelEnvelopeCache::~AudioClipLevelEnvelopeCache() = default;
const AudioClipLevelEnvelope& AudioClipLevelEnvelopeCache::query(const Document& d, const Uuid& clip,
    double first, double last, std::size_t count, std::stop_token stop) {
  const auto published = published_peaks(d, clip);
  auto& cache = *impl_;
  if (!stop.stop_requested() && cache.entry.matches(d, clip, first, last, count, published)) return cache.result;
  cache.result = audio_clip_level_envelope(d, clip, first, last, count, stop);
  cache.entry = {stop.stop_requested() ? nullptr : std::make_unique<Document>(d), clip, first, last, count, published};
  return cache.result;
}
AudioClipLevelEnvelopeCache::Shown AudioClipLevelEnvelopeCache::query_or_prepare(const Document& d, const Uuid& clip,
    double first, double last, std::size_t count, std::function<void()> ready) {
  auto& cache = *impl_;
  // Publish a finished preparation; a cancelled one only frees the worker.
  if (cache.job && cache.job->result.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    auto job = std::move(*cache.job);
    cache.job.reset();
    const bool cancelled = job.worker.get_stop_token().stop_requested();
    auto finished = job.result.get();
    if (!cancelled) {
      cache.result = std::move(finished);
      cache.entry = std::move(job.key);
    }
  }
  const auto shown = [&](bool stale) {
    return Shown{cache.entry.document ? &cache.result : nullptr, cache.entry.first, cache.entry.last, stale};
  };
  const auto published = published_peaks(d, clip);
  if (cache.entry.matches(d, clip, first, last, count, published)) return shown(false);
  if (!graph_writes_gain(d, clip)) {
    if (cache.job) cache.job->worker.request_stop();
    cache.result = audio_clip_level_envelope(d, clip, first, last, count);
    cache.entry = {std::make_unique<Document>(d), clip, first, last, count, published};
    return shown(false);
  }
  if (cache.job) {
    // One worker per clip. A superseded preparation still finishes and is shown (it is
    // newer than the shown one), so a view that keeps moving keeps updating; the query
    // after its `ready` starts the current one.
    return shown(true);
  }
  auto& job = cache.job.emplace();
  job.key = {std::make_unique<Document>(d), clip, first, last, count, published};
  std::promise<AudioClipLevelEnvelope> promise;
  job.result = promise.get_future();
  // The worker owns its document copy, including its lazy indexes.
  job.worker = std::jthread([snapshot = Document(d), clip, first, last, count, ready = std::move(ready),
                             promise = std::move(promise)](std::stop_token stop) mutable {
    try {
      promise.set_value(audio_clip_level_envelope(snapshot, clip, first, last, count, stop));
    } catch (...) {
      promise.set_exception(std::current_exception());
    }
    // After the value is set, so the query this triggers finds it ready.
    if (ready) ready();
  });
  return shown(true);
}
}
