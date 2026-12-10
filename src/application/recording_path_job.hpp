#pragma once
#include "vecto/core/recording_motion.hpp"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace vecto::application {
// Snapshot/worker/publication boundary, matching the existing motion-path job.
// Only display tessellation is reduced; event anchors and evaluated cursor motion
// use the exact source-time filter. No media I/O or worker join in paint/input.
class RecordingPathJob final {
 public:
  struct Request final {
    std::shared_ptr<const core::RecordingInputSource> source;
    core::RecordingCleanup cleanup;
    double first{},last{},clip_first{},clip_last{};
    friend bool operator==(const Request&,const Request&)=default;
  };
  ~RecordingPathJob() { worker_.request_stop(); ++generation_; wake_.notify_all(); }
  void set_ready_callback(std::function<void()> ready) {
    std::lock_guard lock(mutex_); ready_=std::move(ready);
  }
  void request(Request request) {
    std::lock_guard lock(mutex_);
    if (current_ && *current_==request) return;
    ++generation_; current_=request; result_.reset(); pending_=std::move(request); wake_.notify_one();
  }
  std::shared_ptr<const core::RecordingMotion> poll() const {
    std::lock_guard lock(mutex_); return result_;
  }
 private:
  void run(std::stop_token stop) {
    while (!stop.stop_requested()) {
      Request request; std::uint64_t generation{};
      {
        std::unique_lock lock(mutex_);
        wake_.wait(lock,stop,[&]{return pending_.has_value();});
        if (stop.stop_requested()) return;
        request=std::move(*pending_); pending_.reset(); generation=generation_;
      }
      if (!request.source) continue;
      auto result=std::make_shared<core::RecordingMotion>();
      try {
        core::RecordingMotionCache cache;
        // Eight source seconds at most. A malformed/high-rate take cannot create
        // an unbounded preview allocation or silently lose semantic markers.
        for (double tile=std::floor(request.first);tile<request.last && tile<request.first+8;tile+=1) {
          if (stop.stop_requested() || generation_!=generation) break;
          const auto motion=cache.evaluate(request.source,request.cleanup,tile,request.clip_first,request.clip_last);
          if (!motion->error.empty()) { result->error=motion->error; break; }
          for (const auto& point:motion->points) {
            const double seconds=point.input.microseconds/1000000.;
            if (seconds<request.first || seconds>=request.last || seconds<tile || seconds>=tile+1) continue;
            if (result->points.size()>=262144) { result->error="Recording path preview exceeds its sample budget"; break; }
            result->points.push_back(point);
          }
          if (!result->error.empty()) break;
        }
        if (result->points.size()>8192) {
          std::vector<core::RecordingMotionPoint> reduced; reduced.reserve(8192);
          const auto stride=(result->points.size()+4095)/4096;
          for (std::size_t i=0;i<result->points.size();++i) {
            const auto& p=result->points[i];
            if (i%stride && i+1<result->points.size() && !p.anchor && !p.break_before &&
                !result->points[i+1].break_before) continue;
            if (reduced.size()==8192) { result->error="Recording path preview exceeds its event-marker budget"; break; }
            reduced.push_back(p);
          }
          result->points=std::move(reduced);
        }
      } catch (const std::exception& error) { result->error=error.what(); }
      if (!result->error.empty()) result->points.clear();
      {
        std::lock_guard lock(mutex_);
        if (stop.stop_requested() || generation_!=generation) continue;
        result_=std::move(result); if (ready_) ready_();
      }
    }
  }
  mutable std::mutex mutex_;
  std::condition_variable_any wake_;
  std::optional<Request> current_,pending_;
  std::shared_ptr<const core::RecordingMotion> result_;
  std::function<void()> ready_;
  std::atomic_uint64_t generation_{};
  std::jthread worker_{[this](std::stop_token stop){run(stop);}};
};
} // namespace vecto::application
