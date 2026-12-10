#include "vecto/core/depth_ai_analysis.hpp"
#include "optical_flow_disk_cache.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "vecto/core/gpu_memory_pressure.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/video_intent.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <iterator>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>
namespace vecto::core {
namespace {
constexpr std::size_t kDecodedFrames = 16;  // One Field and one Depth of Field read two forms of each frame.
constexpr std::size_t kRegistryAnalyses = 4;  // analyses kept by the registry (soft cap)
constexpr std::size_t kAnalysisBytes = std::size_t(4) << 30;
constexpr unsigned kPreviewSide = 720;
constexpr int kReaderAttempts = 50;
constexpr std::uint32_t kCacheFormat = 1;  // Part of each cache file's name.

// The model's measured GPU peak (12.9 GiB) plus room for the desktop. Never start without it:
// a card that runs out of memory takes the compositor and every other application with it.
constexpr std::uint64_t kGpuBytesNeeded = std::uint64_t(29) << 29;  // 14.5 GiB
constexpr auto kGpuMemoryWait = std::chrono::seconds(60);
constexpr auto kGpuMemoryPoll = std::chrono::milliseconds(500);

std::atomic<std::uint64_t> published_revision{1};

// One model job at a time on this machine's editor: each needs most of a large GPU.
// Jobs start in request order.
class JobQueue final {
 public:
  // Blocks until it is this job's turn. False when stopped first.
  bool enter(std::stop_token stop) {
    std::unique_lock lock(mutex_);
    const auto ticket = next_ticket_++;
    const bool turn = changed_.wait(lock, stop, [&] { return serving_ == ticket; });
    if (turn) return true;
    abandoned_.push_back(ticket);
    return false;
  }
  void leave() {
    std::lock_guard lock(mutex_);
    ++serving_;
    while (std::erase(abandoned_, serving_) > 0) ++serving_;
    changed_.notify_all();
  }

 private:
  std::mutex mutex_;
  std::condition_variable_any changed_;
  std::uint64_t next_ticket_{}, serving_{};
  std::vector<std::uint64_t> abandoned_;
};
JobQueue& job_queue() {
  static JobQueue queue;
  return queue;
}

struct ProviderState final {
  std::mutex mutex;
  DepthAiEstimatorProvider provider;
};
ProviderState& provider_state() {
  static ProviderState state;
  return state;
}
DepthAiEstimatorProvider current_provider() {
  auto& state = provider_state();
  std::lock_guard lock(state.mutex);
  return state.provider;
}

class Analysis final : public DepthAiAnalysis {
 public:
  Analysis(std::weak_ptr<VideoFrameSource> video, std::shared_ptr<const ImagePixels> still, DepthAiAnalysisKey key)
      : video_(std::move(video)), still_(std::move(still)), key_(std::move(key)) {}
  ~Analysis() override { stop(); }

  void start() {
    worker_ = std::jthread([this](std::stop_token stop) {
      try {
        run(stop);
      } catch (const std::exception&) {
        // This diagnostic was allocated before starting the worker. Reporting
        // an allocation failure must not allocate another string on this thread.
        finish(std::move(emergency_error_));
      }
    });
  }

  void stop() {
    worker_.request_stop();
    std::lock_guard lock(mutex_);
    if (estimator_) estimator_->cancel();
    changed_.notify_all();
  }
  // After stop(): waits for the worker to return. Never call from the worker.
  void join() {
    if (worker_.joinable()) worker_.join();
  }

  std::shared_ptr<const ImagePixels> pixels(double seconds, bool wait, DepthAiValues values,
                                            std::stop_token stop) const override {
    std::unique_lock lock(mutex_);
    std::shared_ptr<const std::string> encoded;
    const auto ready = [&] {
      encoded = find(seconds);
      return encoded || finished_;
    };
    if (wait) (void)changed_.wait(lock, stop, ready);
    else (void)ready();
    if (!encoded) return {};
    const auto generation = range_generation_;
    for (const auto& entry : decoded_) {
      if (entry.encoded == encoded && entry.generation == generation && entry.values == values) return entry.pixels;
    }
    const float low = low_, high = high_;
    lock.unlock();
    std::shared_ptr<const ImagePixels> result;
    try {
      result = decode_depth_ai_frame(*encoded, low, high, values);
    } catch (const std::exception&) {
      return {};
    }
    lock.lock();
    if (decoded_.size() >= kDecodedFrames) decoded_.erase(decoded_.begin());
    decoded_.push_back({encoded, generation, values, result});
    return result;
  }

  bool finished() const {
    std::lock_guard lock(mutex_);
    return finished_;
  }
  DepthAiStatus status() const override {
    std::lock_guard lock(mutex_);
    DepthAiStatus status;
    status.analyzed = records_.size();
    status.total = records_.size();
    status.complete = finished_ && error_.empty();
    status.error = error_;
    status.device = device_;
    status.waiting = waiting_;
    if (!finished_ && frame_seconds_ > 0) {
      const auto estimate = std::size_t(std::ceil((key_.source_out - key_.source_in) / frame_seconds_));
      status.total = std::max(status.analyzed + 1, estimate);
    }
    return status;
  }

  std::size_t stored_bytes() const noexcept override {
    std::lock_guard lock(mutex_);
    return bytes_;
  }

 private:
  using Record = OpticalFlowRecord;

  // Later source times than the last frame hold it: a clip's end can round past its last PTS.
  std::shared_ptr<const std::string> find(double seconds) const {
    if (records_.empty()) return {};
    if (still_only_) return records_.front().encoded;
    seconds = depth_ai_lookup_time(seconds);
    const auto after = std::ranges::upper_bound(records_, seconds, {}, &Record::begin);
    if (after == records_.begin()) return records_.front().encoded;
    const auto& record = *std::prev(after);
    if (seconds < record.end) return record.encoded;
    if (finished_ && after == records_.end()) return record.encoded;
    return {};
  }

  void publish(Record record, DepthAiFrameRange range) {
    std::lock_guard lock(mutex_);
    bytes_ += record.encoded->size();
    if (bytes_ > kAnalysisBytes) {
      throw std::runtime_error("This clip is too long for Depth (AI): its depth exceeds the memory budget");
    }
    records_.push_back(std::move(record));
    widen_range(range);
    ++published_revision;
    changed_.notify_all();
  }

  // Monotonic, so one frame's values only move when a later frame goes beyond the range.
  void widen_range(DepthAiFrameRange range) {
    if (range.low < low_ || range.high > high_ || range_generation_ == 0) {
      low_ = std::min(low_, range.low);
      high_ = std::max(high_, range.high);
      ++range_generation_;
    }
  }

  void finish(std::string error) {
    std::lock_guard lock(mutex_);
    error_ = std::move(error);
    device_.clear();
    waiting_.clear();
    finished_ = true;
    ++published_revision;
    changed_.notify_all();
  }

  void reset_results() {
    std::lock_guard lock(mutex_);
    records_.clear();
    decoded_.clear();
    bytes_ = 0;
    low_ = std::numeric_limits<float>::max();
    high_ = std::numeric_limits<float>::lowest();
    range_generation_ = 0;
  }

  [[nodiscard]] std::optional<std::filesystem::path> cache_file() const {
    if (key_.media.empty()) return std::nullopt;
    OpticalFlowAnalysisKey identity;
    identity.media = key_.media + "\n" + key_.model + "\ndepth-ai-" + std::to_string(kCacheFormat);
    identity.source_in = key_.source_in;
    identity.source_out = key_.source_out;
    return optical_flow_cache_file(identity);
  }

  bool load_cached() {
    const auto file = cache_file();
    if (!file) return false;
    std::vector<Record> records;
    if (!load_optical_flow_cache(*file, records) || records.empty()) return false;
    try {
      std::lock_guard lock(mutex_);
      for (const auto& record : records) {
        bytes_ += record.encoded->size();
        widen_range(depth_ai_frame_range(*record.encoded));
      }
      records_ = std::move(records);
      return true;
    } catch (const std::exception&) {
      return false;
    }
  }

  // One attempt on one device. Returns false if stopped.
  bool analyze(std::stop_token stop, bool gpu) {
    const auto provider = current_provider();
    auto estimator = provider.start ? provider.start(key_.model, gpu) : nullptr;
    if (!estimator) throw std::runtime_error("The Depth (AI) model is not installed");
    {
      std::lock_guard lock(mutex_);
      estimator_ = estimator.get();
    }
    struct Clear final {
      Analysis& self;
      ~Clear() {
        std::lock_guard lock(self.mutex_);
        self.estimator_ = nullptr;
      }
    } clear{*this};
    std::exception_ptr feed_error;
    std::jthread feed([&](std::stop_token inner) {
      try {
        if (still_only_) feed_still(*estimator);
        else feed_video(*estimator, stop, inner);
        estimator->finish();
      } catch (...) {
        feed_error = std::current_exception();
        estimator->cancel();
      }
    });
    std::vector<float> depth(kDepthAiInputWidth * kDepthAiInputHeight);
    try {
      while (estimator->next(depth)) {
        {
          std::lock_guard lock(mutex_);
          device_ = estimator->device();
        }
        Timing timing = pop_timing(stop);
        if (stop.stop_requested()) break;
        auto encoded = std::make_shared<const std::string>(encode_depth_ai_frame(depth, content_));
        const auto range = depth_ai_frame_range(*encoded);
        publish({timing.begin, timing.end, std::move(encoded)}, range);
      }
    } catch (...) {
      estimator->cancel();
      feed.request_stop();
      {
        std::lock_guard lock(timing_mutex_);
        timing_changed_.notify_all();
      }
      feed.join();
      if (stop.stop_requested()) return false;
      if (feed_error) std::rethrow_exception(feed_error);
      throw;
    }
    feed.join();
    if (feed_error && !stop.stop_requested()) std::rethrow_exception(feed_error);
    return !stop.stop_requested();
  }

  struct Timing final {
    double begin{}, end{};
  };

  Timing pop_timing(std::stop_token stop) {
    std::unique_lock lock(timing_mutex_);
    timing_changed_.wait(lock, stop, [&] { return !timings_.empty(); });
    if (timings_.empty()) return {};
    const auto timing = timings_.front();
    timings_.pop_front();
    return timing;
  }

  void push_frame(DepthAiEstimator& estimator, const ImagePixels& pixels, std::vector<std::uint8_t>& rgb, Timing timing) {
    depth_ai_input_frame(pixels, rgb);
    {
      std::lock_guard lock(timing_mutex_);
      timings_.push_back(timing);
      timing_changed_.notify_all();
    }
    estimator.push(rgb);
  }

  void feed_still(DepthAiEstimator& estimator) {
    const auto pixels = rgba_pixels(still_);
    if (!pixels) throw std::runtime_error("The image has no readable pixels");
    content_ = depth_ai_content_rect(pixels->width, pixels->height);
    std::vector<std::uint8_t> rgb(kDepthAiInputWidth * kDepthAiInputHeight * 3);
    push_frame(estimator, *pixels, rgb, {0, 1});
  }

  void feed_video(DepthAiEstimator& estimator, std::stop_token stop, std::stop_token inner) {
    // A preview reader may be refused while the shared reader budget is exhausted.
    std::shared_ptr<VideoFrameReader> reader;
    for (int attempt = 0; !reader && attempt < kReaderAttempts && !stop.stop_requested() && !inner.stop_requested(); ++attempt) {
      const auto source = video_.lock();
      if (!source) return;
      reader = source->make_preview_reader(stop, kPreviewSide);
      if (!reader) std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    if (!reader) throw std::runtime_error("The video cannot be read for depth analysis");
    std::vector<std::uint8_t> rgb(kDepthAiInputWidth * kDepthAiInputHeight * 3);
    double time = key_.source_in;
    bool first = true;
    while (time < key_.source_out && !stop.stop_requested() && !inner.stop_requested()) {
      const auto pixels = reader->frame(time);
      if (!pixels || !(pixels->frame_end > pixels->frame_begin) || pixels->frame_end <= time || pixels->half_rgba.empty()) break;
      time = pixels->frame_end;
      if (first) {
        first = false;
        content_ = depth_ai_content_rect(pixels->width, pixels->height);
        std::lock_guard lock(mutex_);
        frame_seconds_ = pixels->frame_end - pixels->frame_begin;
      }
      push_frame(estimator, *pixels, rgb, {pixels->frame_begin, pixels->frame_end});
    }
    if (first && !stop.stop_requested() && !inner.stop_requested()) throw std::runtime_error("The video has no frames in its used range");
  }

  void set_waiting(std::string text) {
    std::lock_guard lock(mutex_);
    waiting_ = std::move(text);
    ++published_revision;
  }

  // Whether the GPU can take the job. Waits for other work to release memory, then gives
  // up and uses the CPU, so a full GPU slows the job but never stops it.
  bool gpu_memory_ready(std::stop_token stop) {
    const auto& pressure = GpuMemoryPressure::instance();
    const auto deadline = std::chrono::steady_clock::now() + kGpuMemoryWait;
    for (;;) {
      const auto status = pressure.status();
      if (!status.known) return true;  // Nothing to go by, for example no canvas yet.
      if (status.peak_budget < kGpuBytesNeeded) return false;  // This GPU can never fit it.
      if (status.free >= kGpuBytesNeeded) return true;
      if (stop.stop_requested() || std::chrono::steady_clock::now() >= deadline) return false;
      set_waiting("GPU memory");
      std::this_thread::sleep_for(kGpuMemoryPoll);
    }
  }

  void run(std::stop_token stop) {
    if (load_cached()) {
      finish({});
      return;
    }
    set_waiting("another depth analysis");
    if (!job_queue().enter(stop)) {
      finish({});
      return;
    }
    struct Leave final {
      ~Leave() { job_queue().leave(); }
    } leave;
    set_waiting({});
    const bool use_gpu = gpu_memory_ready(stop);
    set_waiting({});
    std::string error;
    for (const bool gpu : {true, false}) {
      if (gpu && !use_gpu) continue;
      try {
        if (!analyze(stop, gpu)) {
          finish({});
          return;
        }
        error.clear();
        break;
      } catch (const std::exception& failure) {
        error = failure.what();
        reset_results();
        std::lock_guard lock(timing_mutex_);
        timings_.clear();
      }
      if (stop.stop_requested()) {
        finish({});
        return;
      }
    }
    if (error.empty()) {
      std::vector<Record> records;
      {
        std::lock_guard lock(mutex_);
        records = records_;
      }
      if (const auto file = cache_file()) save_optical_flow_cache(*file, records);
    }
    finish(std::move(error));
    still_.reset();
  }

  std::weak_ptr<VideoFrameSource> video_;
  std::shared_ptr<const ImagePixels> still_;
  const bool still_only_{bool(still_)};
  DepthAiAnalysisKey key_;
  DepthAiContentRect content_;

  std::mutex timing_mutex_;
  std::condition_variable_any timing_changed_;
  std::deque<Timing> timings_;

  mutable std::mutex mutex_;
  mutable std::condition_variable_any changed_;  // _any: waits also end on the caller's stop
  DepthAiEstimator* estimator_{};
  std::vector<Record> records_;
  struct Decoded final {
    std::shared_ptr<const std::string> encoded;
    std::uint64_t generation{};
    DepthAiValues values{};
    std::shared_ptr<const ImagePixels> pixels;
  };
  mutable std::vector<Decoded> decoded_;
  float low_{std::numeric_limits<float>::max()}, high_{std::numeric_limits<float>::lowest()};
  std::uint64_t range_generation_{};
  std::string error_, device_, waiting_;
  std::string emergency_error_{"Depth (AI) analysis failed unexpectedly"};
  std::size_t bytes_{};
  double frame_seconds_{};
  bool finished_{};
  std::jthread worker_;  // Last: joins before the state above is destroyed.
};

struct Registered final {
  std::weak_ptr<VideoFrameSource> video;
  const void* identity{};
  DepthAiAnalysisKey key;
  std::shared_ptr<Analysis> analysis;
  std::uint64_t used{};
};
struct Registry final {
  std::mutex mutex;
  std::vector<Registered> entries;
  std::uint64_t clock{};
};
Registry& analysis_registry() {
  (void)WorkPool::shared();
  // Workers wait in the job queue: it must outlive the analyses this registry holds.
  (void)job_queue();
  static Registry registry;
  return registry;
}

std::shared_ptr<const DepthAiAnalysis> request(const std::shared_ptr<VideoFrameSource>& video,
                                               const std::shared_ptr<const ImagePixels>& still, const DepthAiAnalysisKey& key) {
  if (!depth_ai_model_installed(key.model)) return {};
  std::vector<std::shared_ptr<Analysis>> evicted;  // Stopped outside the lock.
  std::shared_ptr<Analysis> result;
  {
    auto& registry = analysis_registry();
    std::lock_guard lock(registry.mutex);
    auto& entries = registry.entries;
    std::erase_if(entries, [](const Registered& entry) { return entry.identity && entry.video.expired(); });
    const void* identity = video.get();
    for (auto& entry : entries) {
      if (entry.identity != identity || !(entry.key == key)) continue;
      // A failed job is retried once the model changes: see install_depth_ai_estimator.
      entry.used = ++registry.clock;
      return entry.analysis;
    }
    result = std::make_shared<Analysis>(video, still, key);
    result->start();
    entries.push_back({video, identity, key, result, ++registry.clock});
    // Admission evicts finished analyses first (they reload from the disk cache). A
    // running one is stopped only after going unrequested for a while: an analysis the
    // document still evaluates is requested every frame, and stopping it loses its
    // progress. Meanwhile the registry may exceed its cap.
    while (entries.size() > kRegistryAnalyses) {
      const auto unrequested = 2 * entries.size();
      auto oldest = entries.end();
      for (auto entry = entries.begin(); entry != entries.end(); ++entry) {
        if (entry->analysis == result) continue;
        const bool evictable = registry.clock - entry->used > unrequested || entry->analysis->finished();
        if (evictable && (oldest == entries.end() || entry->used < oldest->used)) oldest = entry;
      }
      if (oldest == entries.end()) break;
      evicted.push_back(std::move(oldest->analysis));
      entries.erase(oldest);
    }
  }
  for (const auto& analysis : evicted) analysis->stop();
  return result;
}
} // namespace

void install_depth_ai_estimator(DepthAiEstimatorProvider provider) {
  {
    auto& state = provider_state();
    std::lock_guard lock(state.mutex);
    state.provider = std::move(provider);
  }
  std::vector<Registered> removed;
  {
    auto& registry = analysis_registry();
    std::lock_guard lock(registry.mutex);
    removed.swap(registry.entries);
  }
  for (const auto& entry : removed) entry.analysis->stop();
  ++published_revision;
}

void stop_depth_ai_analyses() {
  std::vector<Registered> removed;
  {
    auto& registry = analysis_registry();
    std::lock_guard lock(registry.mutex);
    removed.swap(registry.entries);
  }
  for (const auto& entry : removed) entry.analysis->stop();
  for (const auto& entry : removed) entry.analysis->join();
}

bool depth_ai_model_installed(const std::string& model) {
  const auto provider = current_provider();
  return provider.installed && provider.installed(model);
}

DepthAiAnalysisKey depth_ai_analysis_key(const ImageIntent& image, std::string_view model) {
  DepthAiAnalysisKey key;
  key.model = std::string(model);
  key.media = image.digest;
  if (image.video) {
    key.source_in = image.video->source_in;
    key.source_out = video_source_out(*image.video);
  }
  return key;
}

std::shared_ptr<const DepthAiAnalysis> request_depth_ai_analysis(const std::shared_ptr<VideoFrameSource>& video,
                                                                 const DepthAiAnalysisKey& key) {
  if (!video || !(key.source_out > key.source_in)) return {};
  return request(video, nullptr, key);
}

std::shared_ptr<const DepthAiAnalysis> request_depth_ai_analysis(const std::shared_ptr<const ImagePixels>& still,
                                                                 const DepthAiAnalysisKey& key) {
  if (!still || key.media.empty()) return {};
  return request(nullptr, still, key);
}

std::uint64_t depth_ai_analysis_revision() noexcept {
  return published_revision.load();
}
} // namespace vecto::core
