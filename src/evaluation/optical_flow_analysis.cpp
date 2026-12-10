#include "vecto/core/optical_flow_analysis.hpp"
#include "optical_flow_chain.hpp"
#include "optical_flow_codec.hpp"
#include "optical_flow_disk_cache.hpp"
#include "optical_flow_frames.hpp"
#include "optical_flow_grid_build.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/optical_flow_field.hpp"
#include "vecto/core/video_intent.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
namespace vecto::core {
namespace {
constexpr std::size_t kDecodedGrids = 8;                   // decoded grids kept per analysis
constexpr std::size_t kRegistryAnalyses = 8;               // analyses kept by the registry (soft cap)
constexpr std::size_t kAnalysisBytes = std::size_t(768) << 20; // compressed storage per analysis
constexpr double kRepeatChange = .004;                     // mean luma change of a repeated frame
std::atomic<std::uint64_t> published_revision{1};

double luma_change(const OpticalFlowLuma& a, const OpticalFlowLuma& b) {
  if (a.bytes.size() != b.bytes.size() || a.bytes.empty()) return 1;
  std::uint64_t sum{};
  for (std::size_t i = 0; i < a.bytes.size(); ++i) sum += std::uint64_t(std::abs(int(a.bytes[i]) - int(b.bytes[i])));
  return double(sum) / (255. * double(a.bytes.size()));
}

class Analysis final : public OpticalFlowAnalysis {
 public:
  Analysis(std::weak_ptr<VideoFrameSource> source, OpticalFlowAnalysisKey key)
      : source_(std::move(source)), key_(key), chain_(key.estimate, key.drift_interval) {}
  ~Analysis() override { stop(); }
  void start() {
    worker_ = std::jthread([this](std::stop_token stop) {
      try {
        run(stop);
      } catch (const std::exception&) {
        // Allocate the fallback diagnostic before starting this thread.
        std::lock_guard lock(mutex_);
        if (error_.empty()) error_ = std::move(emergency_error_);
        finished_ = true;
        ++published_revision;
        changed_.notify_all();
      }
    });
  }
  void stop() {
    worker_.request_stop();
    std::lock_guard lock(mutex_);
    changed_.notify_all();
  }
  std::shared_ptr<const OpticalFlowGrid> grid(double seconds, bool wait, std::uint8_t parts,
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
    for (const auto& entry : decoded_)
      if (entry.encoded == encoded && (entry.parts & parts) == parts) return entry.grid;
    lock.unlock();
    std::shared_ptr<const OpticalFlowGrid> grid;
    try { grid = decode_optical_flow_grid(*encoded, parts); } catch (const std::exception&) { return {}; }
    lock.lock();
    if (decoded_.size() >= kDecodedGrids) decoded_.erase(decoded_.begin());
    decoded_.push_back({encoded, parts, grid});
    return grid;
  }
  bool finished() const {
    std::lock_guard lock(mutex_);
    return finished_;
  }
  OpticalFlowStatus status() const override {
    std::lock_guard lock(mutex_);
    OpticalFlowStatus status{records_.size(), records_.size(), finished_ && error_.empty(), error_};
    if (!finished_ && frame_seconds_ > 0)
      status.total = std::max(status.analyzed + 1, std::size_t(std::ceil((key_.source_out - key_.source_in) / frame_seconds_)));
    return status;
  }
  std::size_t stored_bytes() const noexcept override {
    std::lock_guard lock(mutex_);
    return bytes_;
  }

 private:
  using Record = OpticalFlowRecord;
  struct Sample final { double begin{}, end{}; };
  // A pair of unique frames and every sample whose movement it describes.
  struct Job final {
    std::shared_ptr<const OpticalFlowLuma> from, to;
    double gap{1}, frame_seconds{};
    std::vector<Sample> samples; // repeats of `from`, then the `to` sample
    std::array<std::vector<float>, 2> flow; // forward (from -> to), backward (to -> from)
    std::shared_ptr<const std::string> encoded;
    std::size_t pair{}; // `to` is unique frame `pair`; `from` is `pair - 1`
    std::shared_ptr<OpticalFlowGrid> grid; // accumulated analyses: Per Frame part until published
  };
  std::shared_ptr<const std::string> find(double seconds) const {
    if (records_.empty()) return {};
    auto next = std::ranges::upper_bound(records_, seconds, {}, &Record::begin);
    if (next == records_.begin()) return seconds > records_.front().begin - frame_seconds_ ? records_.front().encoded : nullptr;
    const auto& record = *std::prev(next);
    if (seconds < record.end || (finished_ && next == records_.end())) return record.encoded;
    return {};
  }
  void fail(std::string message) {
    std::lock_guard lock(mutex_);
    if (error_.empty()) error_ = std::move(message);
  }
  void run(std::stop_token stop) {
    const auto cache = optical_flow_cache_file(key_);
    std::vector<Record> cached;
    if (cache && load_optical_flow_cache(*cache, cached)) {
      std::lock_guard lock(mutex_);
      for (const auto& record : cached) bytes_ += record.encoded->size();
      records_ = std::move(cached);
      if (!records_.empty()) frame_seconds_ = records_.front().end - records_.front().begin;
      finished_ = true;
      ++published_revision;
      changed_.notify_all();
      return;
    }
    try { analyze(stop); } catch (const std::exception& error) { fail(error.what()); }
    if (cache && !stop.stop_requested()) {
      std::vector<Record> finished;
      { std::lock_guard lock(mutex_); if (error_.empty()) finished = records_; }
      if (!finished.empty()) save_optical_flow_cache(*cache, finished);
    }
    std::lock_guard lock(mutex_);
    finished_ = true;
    ++published_revision;
    changed_.notify_all();
  }
  void analyze(std::stop_token stop) {
    OpticalFlowFrameQueue frames(source_, key_.source_in, key_.source_out, key_.max_side);
    std::stop_callback cancel(stop, [&] { frames.stop(); });
    // Enough frame pairs per batch to occupy the pool (two estimates per pair).
    const std::size_t batch = std::clamp<std::size_t>(WorkPool::shared().lanes() / 2, 4, 32);
    std::vector<Job> jobs;
    std::shared_ptr<const OpticalFlowLuma> anchor;
    std::vector<Sample> repeats;
    std::optional<Sample> first;
    double previous_change = 1;
    std::size_t sample_index{}, pairs{};
    while (!stop.stop_requested()) {
      auto frame = frames.next();
      if (!frame) break;
      const Sample sample{frame->begin, frame->end};
      auto luma = std::move(frame->luma);
      const auto index = sample_index++;
      if (!anchor) {
        anchor = std::move(luma); first = sample;
        if (key_.accumulated) {
          if (key_.reference_frame == 0) { reference_unique_ = 0; chain_.expect_reference(0); }
          chain_.add_first(anchor);
        }
        std::lock_guard lock(mutex_);
        frame_seconds_ = sample.end - sample.begin;
        continue;
      }
      // Repeated cadence frames (e.g. 24p delivered at 30p) share the movement of
      // the following unique pair, spread evenly over the repeats.
      const double change = luma_change(*anchor, *luma);
      if (change < kRepeatChange && change < .15 * previous_change && repeats.size() < 2) {
        // A repeat shows the previous unique frame, so it shares its reference status.
        if (key_.accumulated && index == key_.reference_frame) { reference_unique_ = pairs; chain_.expect_reference(pairs); }
        repeats.push_back(sample);
        continue;
      }
      previous_change = change;
      Job job{anchor, luma, double(repeats.size() + 1), sample.end - sample.begin, std::move(repeats), {}, {}, 0, {}};
      job.samples.push_back(sample);
      job.pair = ++pairs;
      if (key_.accumulated && index == key_.reference_frame) { reference_unique_ = job.pair; chain_.expect_reference(job.pair); }
      repeats.clear();
      anchor = std::move(luma);
      jobs.push_back(std::move(job));
      if (jobs.size() == batch) { estimate(jobs, first, stop); jobs.clear(); }
    }
    if (!jobs.empty() && !stop.stop_requested()) estimate(jobs, first, stop);
    // A reference beyond the analyzed range becomes the last frame.
    if (key_.accumulated && !stop.stop_requested() && pairs > 0) {
      if (!chain_.has_reference()) chain_.set_reference(reference_unique_.value_or(pairs));
      chain_.finish();
      publish_accumulated(first);
    }
    // Trailing repeats hold the last movement.
    if (!repeats.empty() && !stop.stop_requested()) {
      std::lock_guard lock(mutex_);
      if (!records_.empty()) for (const auto& sample : repeats) records_.push_back({sample.begin, sample.end, records_.back().encoded});
      changed_.notify_all();
    }
  }
  void estimate(std::vector<Job>& jobs, std::optional<Sample>& first, std::stop_token stop) {
    while (estimators_.size() < jobs.size() * 2) {
      auto estimator = make_optical_flow_estimator();
      if (!estimator) throw std::runtime_error("Optical flow analysis is unavailable in this build");
      estimators_.push_back(std::move(estimator));
    }
    {
      WorkGroup group;
      for (std::size_t j = 0; j < jobs.size(); ++j)
        for (std::size_t direction = 0; direction < 2; ++direction)
          group.run([&, j, direction] {
            if (stop.stop_requested()) return;
            auto& job = jobs[j];
            estimators_[j * 2 + direction]->estimate(direction ? *job.to : *job.from, direction ? *job.from : *job.to,
                key_.estimate, job.flow[direction]);
          });
      group.wait();
    }
    if (stop.stop_requested()) return;
    {
      WorkGroup group;
      for (auto& job : jobs)
        group.run([this, &job] {
          auto grid = build_optical_flow_grid(*job.from, *job.to, job.flow[0], job.flow[1], job.gap);
          grid.source_frame_seconds = job.frame_seconds;
          if (key_.accumulated) {
            job.grid = std::make_shared<OpticalFlowGrid>(std::move(grid));
            for (auto& flow : job.flow) quantize_optical_flow_field(flow);
            return;
          }
          job.encoded = std::make_shared<const std::string>(encode_optical_flow_grid(grid));
          job.flow = {};
        });
      group.wait();
    }
    if (key_.accumulated) {
      // Chain in pair order; frames publish once their accumulated maps exist.
      for (auto& job : jobs) {
        chain_.add_pair(job.to->width, job.to->height, job.flow[0], job.flow[1], job.to);
        job.flow = {}; job.from.reset(); job.to.reset();
        pending_.push_back(std::move(job));
        if (reference_unique_ && !chain_.has_reference() && pending_.back().pair >= *reference_unique_)
          chain_.set_reference(*reference_unique_);
      }
      publish_accumulated(first);
      return;
    }
    std::lock_guard lock(mutex_);
    for (const auto& job : jobs) {
      // The first sample has no predecessor; it shares the first pair's movement.
      if (first) { records_.push_back({first->begin, first->end, job.encoded}); first.reset(); }
      for (const auto& sample : job.samples) records_.push_back({sample.begin, sample.end, job.encoded});
      bytes_ += job.encoded->size();
    }
    ++published_revision;
    changed_.notify_all();
    if (bytes_ > kAnalysisBytes)
      throw std::runtime_error("Optical flow analysis exceeds its memory budget; lower the Analysis Resolution");
  }

  // Publishes pending jobs, in order, whose accumulated maps are ready: the `to`
  // sample uses its own frame, repeats and the first sample their `from` frame.
  void publish_accumulated(std::optional<Sample>& first) {
    // Leading pending jobs whose accumulated maps are ready, encoded in parallel.
    struct Ready final {
      Job* job; const OpticalFlowAccumulatedFrame *from, *to;
      std::shared_ptr<const std::string> previous, current;
    };
    std::vector<Ready> ready;
    for (auto& job : pending_) {
      const auto* to = chain_.frame(job.pair);
      const auto* from = chain_.frame(job.pair - 1);
      if (!to || !from) break;
      ready.push_back({&job, from, to, {}, {}});
    }
    if (ready.empty()) return;
    std::atomic<std::size_t> bytes{};
    const auto compose = [&](const Job& job, const OpticalFlowAccumulatedFrame& frame) {
      auto grid = *job.grid;
      grid.accumulated = true;
      grid.forward = frame.forward; grid.inverse = frame.inverse;
      grid.forward_confidence = frame.forward_confidence; grid.inverse_confidence = frame.inverse_confidence;
      grid.accumulated_translation = frame.translation; grid.accumulated_similarity = frame.similarity;
      auto encoded = std::make_shared<const std::string>(encode_optical_flow_grid(grid));
      bytes += encoded->size();
      return encoded;
    };
    {
      WorkGroup group;
      for (std::size_t i = 0; i < ready.size(); ++i)
        group.run([&, i] {
          auto& item = ready[i];
          if ((i == 0 && first) || item.job->samples.size() > 1) item.previous = compose(*item.job, *item.from);
          item.current = compose(*item.job, *item.to);
        });
      group.wait();
    }
    std::vector<Record> records;
    for (auto& item : ready) {
      const auto& job = *item.job;
      if (first) { records.push_back({first->begin, first->end, item.previous}); first.reset(); }
      for (std::size_t i = 0; i + 1 < job.samples.size(); ++i) records.push_back({job.samples[i].begin, job.samples[i].end, item.previous});
      records.push_back({job.samples.back().begin, job.samples.back().end, item.current});
      chain_.release(job.pair - 1);
    }
    pending_.erase(pending_.begin(), pending_.begin() + std::ptrdiff_t(ready.size()));
    if (records.empty()) return;
    std::lock_guard lock(mutex_);
    records_.insert(records_.end(), records.begin(), records.end());
    bytes_ += bytes;
    ++published_revision;
    changed_.notify_all();
    if (bytes_ > kAnalysisBytes)
      throw std::runtime_error("Optical flow analysis exceeds its memory budget; lower the Analysis Resolution");
  }

  std::weak_ptr<VideoFrameSource> source_;
  OpticalFlowAnalysisKey key_;
  OpticalFlowChain chain_;            // worker-owned (accumulated analyses)
  std::deque<Job> pending_;           // worker-owned: estimated, awaiting accumulated maps
  std::optional<std::size_t> reference_unique_; // worker-owned
  std::vector<std::unique_ptr<OpticalFlowEstimator>> estimators_; // worker-owned
  mutable std::mutex mutex_;
  mutable std::condition_variable_any changed_;  // _any: waits also end on the caller's stop
  std::vector<Record> records_;
  struct Decoded final {
    std::shared_ptr<const std::string> encoded;
    std::uint8_t parts{};
    std::shared_ptr<const OpticalFlowGrid> grid;
  };
  mutable std::vector<Decoded> decoded_;
  std::string error_;
  std::string emergency_error_{"Optical flow analysis failed unexpectedly"};
  std::size_t bytes_{};
  double frame_seconds_{};
  bool finished_{};
  std::jthread worker_; // last: joins before the state above is destroyed
};

struct Registered final {
  std::weak_ptr<VideoFrameSource> source;
  const VideoFrameSource* identity{};
  OpticalFlowAnalysisKey key;
  std::shared_ptr<Analysis> analysis;
  std::uint64_t used{};
};
struct Registry final {
  std::mutex mutex;
  std::vector<Registered> entries;
  std::uint64_t clock{};
};
// Destroying the registry joins analyses that may still run at exit. It is created
// after the shared work pool their workers use, so it is destroyed before the pool.
Registry& analysis_registry() {
  (void)WorkPool::shared();
  static Registry registry;
  return registry;
}
} // namespace

bool optical_flow_needs_accumulation(const Document& document, const FieldIntent& field) {
  const auto* track = document.find_raw_only_animation_track(field.id, "field.optical_flow.mode");
  return field.optical_flow.mode == OpticalFlowMode::accumulated || (track && track->enabled && !track->keys.empty());
}
std::uint64_t optical_flow_analysis_revision() noexcept { return published_revision.load(); }
OpticalFlowAnalysisKey optical_flow_analysis_key(const ImageIntent& image, const OpticalFlowAnalysisSettings& settings,
    bool accumulated) {
  OpticalFlowAnalysisKey key;
  key.accumulated = accumulated;
  key.reference_frame = settings.reference_frame;
  key.drift_interval = optical_flow_drift_interval(settings.drift_correction);
  key.media = image.digest;
  key.estimate = {settings.quality, settings.smoothness};
  key.max_side = optical_flow_max_side(settings.resolution);
  if (image.video) { key.source_in = image.video->source_in; key.source_out = video_source_out(*image.video); }
  return key;
}
std::shared_ptr<const OpticalFlowAnalysis> request_optical_flow_analysis(
    const std::shared_ptr<VideoFrameSource>& source, const OpticalFlowAnalysisKey& key) {
  if (!source || !optical_flow_available() || !(key.source_out > key.source_in) || key.max_side < 16) return {};
  std::vector<std::shared_ptr<Analysis>> evicted; // stopped outside the lock
  std::shared_ptr<Analysis> result;
  {
    auto& registry = analysis_registry();
    std::lock_guard lock(registry.mutex);
    auto& entries = registry.entries;
    std::erase_if(entries, [](const Registered& entry) { return entry.source.expired(); });
    for (auto& entry : entries)
      if (entry.identity == source.get() && entry.key == key) { entry.used = ++registry.clock; return entry.analysis; }
    result = std::make_shared<Analysis>(source, key);
    result->start();
    entries.push_back({source, source.get(), key, result, ++registry.clock});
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
} // namespace vecto::core
