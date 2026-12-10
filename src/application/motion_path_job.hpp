#pragma once

#include "vecto/core/motion_path.hpp"
#include "motion_path_pool_diagnostic.hpp"
#include "motion_path_job_trace.hpp"
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace vecto::application {

// Same snapshot/worker/poll ownership as the desktop bake and image jobs. A
// persistent sequential worker avoids joining an obsolete evaluation on input.
// All public methods except destruction belong to the caller (UI) thread.
class MotionPathJob final {
 public:
  struct Entry final {
    core::MotionPathCache::Input input;
    std::optional<core::MotionPathRange> range;
    std::size_t dot_budget{100};
    friend bool operator==(const Entry&, const Entry&) = default;
  };
  struct Request final {
    std::vector<Entry> entries;
    double fps{24};
    friend bool operator==(const Request&, const Request&) = default;
  };
  using Paths = std::vector<std::shared_ptr<const core::MotionPath>>;

  void begin_trace() {
    std::lock_guard lock(mutex_);
    ++trace_session_;
    trace_enabled_ = true;
    trace_ = {};
    trace_.events.reserve(MotionPathJobTrace::capacity);
    trace_.resolves.reserve(MotionPathJobTrace::capacity);
    consumed_paths_.clear();
  }
  MotionPathJobTrace end_trace() {
    std::lock_guard lock(mutex_);
    trace_enabled_ = false;
    consumed_paths_.clear();
    return std::exchange(trace_, {});
  }
  [[nodiscard]] std::optional<MotionPathJobTrace::ResultKey> traced_result_for(
      const std::shared_ptr<const core::MotionPath>& path) const {
    if (path && std::ranges::find(consumed_paths_, path) != consumed_paths_.end())
      return consumed_key_;
    return std::nullopt;
  }

  // Called under the publication lock on the worker: enqueue only, do not throw
  // or call back into this job. Clearing synchronizes with in-flight notification,
  // so the UI receiver can detach before its own teardown without joining work.
  void set_ready_callback(std::function<void()> callback) {
    std::lock_guard lock(mutex_);
    ready_callback_ = std::move(callback);
  }

  ~MotionPathJob() {
    worker_.request_stop();
    { std::lock_guard lock(mutex_); cancellation_.request_stop(); }
    wake_.notify_all();
    // jthread joins before worker-accessed state is destroyed.
  }

  void request(Request next) {
    if (next.entries.size() > 128) next.entries.clear();
    if (current_ && *current_ == next) return;
    Paths retained(next.entries.size());
    // A request whose every entry was already refined (e.g. a selection toggling
    // between owner subsets) completes here, without a worker preview/refine
    // round trip that would present the same paths again.
    bool refined = !next.entries.empty();
    for (std::size_t i = 0; i < next.entries.size(); ++i) {
      if (current_ && current_->fps == next.fps) {
        const auto found = std::ranges::find(current_->entries, next.entries[i]);
        if (found != current_->entries.end())
          retained[i] = paths_[static_cast<std::size_t>(found - current_->entries.begin())];
      }
      const auto kept = std::ranges::find_if(refined_, [&](const Refined& item) {
        return item.fps == next.fps && item.entry == next.entries[i];
      });
      if (kept != refined_.end()) retained[i] = kept->path;
      else refined = false;
    }
    paths_ = std::move(retained);
    current_ = std::make_shared<const Request>(std::move(next));
    busy_ = !current_->entries.empty() && !refined; failed_ = false;
    {
      std::lock_guard lock(mutex_);
      ++generation_; cancellation_.request_stop(); cancellation_ = std::stop_source{};
      if (result_) trace_event(result_->session, result_->generation,
          result_->refined, "superseded_result");
      if (pending_) trace_event(pending_->session, pending_->generation, -1, "superseded_pending");
      result_.reset(); pending_.reset();
      if (!refined) {
        pending_ = Work{current_, generation_, cancellation_.get_token(),
            trace_enabled_ ? trace_session_ : 0};
        trace_event(pending_->session, generation_, -1, "requested");
      }
    }
    if (refined) return;
    if (!worker_.joinable() && busy_)
      worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
    wake_.notify_one();
  }

  // Caller-thread check against the immutable request already owned by this job.
  // Frame/range-dependent pivots and display ranges remain the caller's concern.
  [[nodiscard]] bool matches_source(const core::Document& document,
      std::span<const core::Uuid> owners, double fps) const {
    if (!current_ || current_->fps != fps || current_->entries.size() != owners.size()) return false;
    for (std::size_t i = 0; i < owners.size(); ++i) {
      const auto& input = current_->entries[i].input;
      if (input.owner != owners[i] || !core::MotionPathCache::input_matches(document, input)) return false;
    }
    return true;
  }

  [[nodiscard]] bool ready() {
    std::lock_guard lock(mutex_);
    return result_.has_value();
  }
  bool poll() {
    std::lock_guard lock(mutex_);
    if (!result_) return false;
    auto result = std::exchange(result_, {});
    if (result->generation != generation_) return false;
    trace_event(result->session, result->generation, result->refined, "consumed");
    if (trace_enabled_ && result->session == trace_session_) {
      consumed_paths_ = result->paths;
      consumed_key_ = {result->generation, result->refined};
    }
    paths_ = std::move(result->paths);
    busy_ = !result->refined; failed_ = result->failed;
    if (result->refined && !result->failed) retain_refined();
    return true;
  }
  [[nodiscard]] const Paths& paths() const { return paths_; }
  [[nodiscard]] bool busy() const { return busy_; }
  [[nodiscard]] bool failed() const { return failed_; }

 private:
  struct Work final {
    std::shared_ptr<const Request> request;
    std::uint64_t generation{};
    std::stop_token stop;
    std::uint64_t session{};
  };
  struct Result final {
    std::uint64_t generation{};
    Paths paths;
    bool refined{}, failed{};
    std::uint64_t session{};
  };
  // Recently refined paths by complete request entry, bounded; caller thread only.
  struct Refined final {
    double fps{};
    Entry entry;
    std::shared_ptr<const core::MotionPath> path;
  };
  static constexpr std::size_t refined_capacity = 256;
  std::vector<Refined> refined_;
  void retain_refined() {
    for (std::size_t i = 0; i < current_->entries.size() && i < paths_.size(); ++i) {
      if (!paths_[i]) continue;
      const auto& entry = current_->entries[i];
      const auto kept = std::ranges::find_if(refined_, [&](const Refined& item) {
        return item.fps == current_->fps && item.entry == entry;
      });
      if (kept != refined_.end()) kept->path = paths_[i];
      else refined_.push_back({current_->fps, entry, paths_[i]});
    }
    if (refined_.size() > refined_capacity)
      refined_.erase(refined_.begin(), refined_.end() - refined_capacity);
  }
  // Caller holds mutex_. No clocks, allocation or records when tracing is off.
  void trace_event(std::uint64_t session, std::uint64_t generation, int phase,
                   const char* stage) {
    if (!trace_enabled_ || session != trace_session_) return;
    if (trace_.events.size() == MotionPathJobTrace::capacity) {
      trace_.overflow = true;
      return;
    }
    trace_.events.push_back({generation, phase, stage, MotionPathJobTrace::now_ns(),
        MotionPathJobTrace::thread_cpu_ns()});
  }
  void publish(Result result, const Work& work) {
    std::lock_guard lock(mutex_);
    if (!work.stop.stop_requested() && work.generation == generation_) {
      if (result_) trace_event(result_->session, result_->generation,
          result_->refined, "superseded_result");
      result.session = work.session;
      trace_event(work.session, work.generation, result.refined,
          result.failed ? "published_failure" : "published");
      result_ = std::move(result);
      if (ready_callback_) ready_callback_();
    } else trace_event(work.session, work.generation, result.refined, "cancelled");
  }
  void run(std::stop_token stop) {
    std::map<std::string, core::MotionPathCache> caches;
    while (!stop.stop_requested()) {
      Work work;
      {
        std::unique_lock lock(mutex_);
        wake_.wait(lock, [&] { return stop.stop_requested() || pending_.has_value(); });
        if (stop.stop_requested()) return;
        work = std::move(*pending_); pending_.reset();
        trace_event(work.session, work.generation, -1, "worker_start");
      }
      const auto& request = *work.request;
      std::erase_if(caches, [&](const auto& cached) {
        return !std::ranges::any_of(request.entries, [&](const Entry& entry) {
          return entry.input.owner.text() == cached.first;
        });
      });
      if (request.entries.empty()) continue;
      try {
        // Publish bounded preview first; immediately refine without another input
        // event, including after release or audition cancellation.
        for (bool preview : {true, false}) {
          if (work.session) {
            std::lock_guard lock(mutex_);
            trace_event(work.session, work.generation, !preview, "pass_start");
          }
          Result result{work.generation, {}, !preview};
          std::vector<MotionPathJobTrace::Resolve> resolves;
          if (work.session) resolves.reserve(request.entries.size());
          // Declared first: its final row observes complete pool destruction.
          auto diagnostic = MotionPathPoolDiagnostic::enabled()
              ? std::make_unique<MotionPathPoolDiagnostic>(work.generation, preview) : nullptr;
           core::MotionPathCache::SharedSamples shared(diagnostic
               ? diagnostic.get() : std::pmr::get_default_resource(),
               diagnostic ? diagnostic->pool_options() : std::pmr::pool_options{});
          for (const auto& entry : request.entries) {
            if (work.stop.stop_requested() || stop.stop_requested()) break;
            auto& cache = caches[entry.input.owner.text()];
            MotionPathJobTrace::Resolve measured;
            core::MotionPathCache::SamplingProfile profile;
            std::int64_t start_cpu{-1};
            if (work.session) {
              measured.generation = work.generation; measured.phase = !preview;
              measured.owner_index = result.paths.size();
              measured.builds = cache.build_count(); measured.probes = cache.sample_count();
              measured.evaluations = shared.evaluation_count(); measured.shared_hits = shared.hit_count();
              measured.begin_ns = MotionPathJobTrace::now_ns();
              start_cpu = MotionPathJobTrace::thread_cpu_ns();
            }
            result.paths.push_back(cache.resolve(entry.input,
                entry.range ? entry.range->first : 0, request.fps, entry.range,
                entry.dot_budget, &shared, preview, work.stop, work.session ? &profile : nullptr));
            if (work.session) {
              measured.end_ns = MotionPathJobTrace::now_ns();
              const auto end_cpu = MotionPathJobTrace::thread_cpu_ns();
              measured.thread_cpu_ns = start_cpu >= 0 && end_cpu >= start_cpu ? end_cpu - start_cpu : -1;
              measured.stage_end_ns = profile.stage_end_ns;
              measured.builds = cache.build_count() - measured.builds;
              measured.probes = cache.sample_count() - measured.probes;
              measured.evaluations = shared.evaluation_count() - measured.evaluations;
              measured.shared_hits = shared.hit_count() - measured.shared_hits;
              resolves.push_back(measured);
            }
          }
          if (work.session) {
            std::lock_guard lock(mutex_);
            if (trace_enabled_ && work.session == trace_session_) {
              const auto count = std::min(resolves.size(), MotionPathJobTrace::capacity - trace_.resolves.size());
              trace_.resolves.insert(trace_.resolves.end(), resolves.begin(), resolves.begin() + count);
              trace_.overflow |= count != resolves.size();
            }
          }
          if (diagnostic) diagnostic->observe(shared.retained_count(),
              shared.evaluation_count(), shared.hit_count(),
               work.stop.stop_requested() || stop.stop_requested(), shared.pool_options());
          if (work.stop.stop_requested() || stop.stop_requested()) {
            if (work.session) {
              std::lock_guard lock(mutex_);
              trace_event(work.session, work.generation, !preview, "cancelled");
            }
            break;
          }
          publish(std::move(result), work);
        }
      } catch (const std::exception&) {
        publish({work.generation, Paths(request.entries.size()), true, true}, work);
      }
    }
  }

  std::shared_ptr<const Request> current_;
  Paths paths_;
  bool busy_{}, failed_{};
  std::mutex mutex_;
  std::function<void()> ready_callback_;
  std::condition_variable wake_;
  std::uint64_t generation_{};
  std::stop_source cancellation_;
  std::optional<Work> pending_;
  std::optional<Result> result_;
  bool trace_enabled_{};
  std::uint64_t trace_session_{};
  MotionPathJobTrace trace_;
  Paths consumed_paths_;
  MotionPathJobTrace::ResultKey consumed_key_;
  std::jthread worker_;
};

}  // namespace vecto::application
