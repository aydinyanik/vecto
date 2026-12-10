#include "tracking_lane.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/work_pool.hpp"
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
namespace vecto::core {
namespace {
class Lane final {
 public:
  Lane() : worker_([this] { run(); }) {}
  ~Lane() {
    { std::lock_guard lock(mutex_); shutdown_ = true; stop_.request_stop(); pending_stop_.request_stop(); }
    wake_.notify_one(); worker_.join();
  }
  void submit(std::stop_source stop, std::function<void()> work) {
    std::lock_guard lock(mutex_);
    if (work_ && !pending_stop_.stop_requested()) throw std::runtime_error("A motion analysis is already queued");
    pending_stop_ = std::move(stop); work_ = std::move(work); wake_.notify_one();
  }
 private:
  void run() {
    for (;;) {
      std::unique_lock lock(mutex_); wake_.wait(lock, [this] { return shutdown_ || bool(work_); });
      if (shutdown_ && !work_) return;
      auto work = std::exchange(work_, {}); stop_ = pending_stop_; lock.unlock();
      // TrackingJob owns the exception-to-diagnostic boundary, including publication.
      work(); work = {};
      lock.lock();
      if (shutdown_) return;
    }
  }
  std::mutex mutex_;
  std::condition_variable wake_;
  std::function<void()> work_;
  std::stop_source stop_, pending_stop_;
  bool shutdown_{};
  std::thread worker_;
};
}
void submit_tracking_analysis(std::stop_source stop, std::function<void()> work) {
  (void)PlaybackCache::instance(); (void)WorkPool::shared();
  static Lane lane;
  lane.submit(std::move(stop), std::move(work));
}
}
