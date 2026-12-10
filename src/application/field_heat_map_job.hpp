#pragma once

#include "../evaluation/field_heat_map.hpp"
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace vecto::application {

// One persistent, lazy worker and one replaceable pending request. Like the
// motion-path job, public methods are UI-thread-only; publication is versioned.
class FieldHeatMapJob final {
 public:
  ~FieldHeatMapJob() {
    worker_.request_stop();
    { std::lock_guard lock(mutex_); cancellation_.request_stop(); }
    wake_.notify_all();
  }

  void request(core::FieldHeatMapRequest next) {
    if (current_ && *current_ == next) return;
    // Keep the completed preview through camera, parameter and quality changes.
    // Its own world bounds keep it aligned until the replacement is published.
    // Retire it immediately only when the selected source Fields change.
    const bool retain_map = current_ &&
        std::equal(current_->sources.begin(), current_->sources.end(),
                   next.sources.begin(), next.sources.end(), [](const auto& a, const auto& b) {
                     return a.field.id == b.field.id;
                   });
    if (retain_map && busy_) {
      // Continuous edits: let the running sample finish and publish, then run
      // only the latest request. Cancelling here would starve the preview until
      // input stops, so a drag would appear to jump on release.
      current_ = std::move(next);
      std::lock_guard lock(mutex_);
      pending_ = current_;
      wake_.notify_all();
      return;
    }
    auto retained_map = retain_map ? std::move(map_) : nullptr;
    clear();
    map_ = std::move(retained_map);
    if (next.sources.empty()) return;
    current_ = std::move(next);
    busy_ = true;
    {
      std::lock_guard lock(mutex_);
      pending_ = current_;
    }
    if (!worker_.joinable()) worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
    wake_.notify_all();
  }

  void clear() {
    std::lock_guard lock(mutex_);
    ++generation_;
    cancellation_.request_stop();
    pending_.reset();
    ready_.reset();
    current_.reset();
    map_.reset();
    busy_ = false;
  }

  bool poll() {
    std::lock_guard lock(mutex_);
    if (!ready_) return false;
    map_ = std::move(ready_);
    busy_ = pending_.has_value() || running_;
    return true;
  }
  [[nodiscard]] bool busy() const noexcept { return busy_; }
  [[nodiscard]] const std::shared_ptr<const core::FieldHeatMap>& map() const noexcept { return map_; }

 private:
  void run(std::stop_token stop) {
    while (!stop.stop_requested()) {
      core::FieldHeatMapRequest input;
      std::uint64_t generation{};
      std::stop_token cancel;
      {
        std::unique_lock lock(mutex_);
        if (!wake_.wait(lock, stop, [this] { return pending_.has_value(); })) return;
        input = std::move(*pending_);
        pending_.reset();
        generation = generation_;
        cancellation_ = std::stop_source{};
        cancel = cancellation_.get_token();
        running_ = true;
      }
      auto sampled = core::sample_field_heat_map(input, cancel);
      std::lock_guard lock(mutex_);
      running_ = false;
      if (generation == generation_ && !cancel.stop_requested()) ready_ = std::move(sampled);
    }
  }

  std::optional<core::FieldHeatMapRequest> current_;
  std::shared_ptr<const core::FieldHeatMap> map_;
  bool busy_{};
  std::mutex mutex_;
  std::condition_variable_any wake_;
  std::optional<core::FieldHeatMapRequest> pending_;
  bool running_{};
  std::shared_ptr<const core::FieldHeatMap> ready_;
  std::uint64_t generation_{};
  std::stop_source cancellation_;
  // Joins before any worker-accessed state is destroyed.
  std::jthread worker_;
};

}  // namespace vecto::application
