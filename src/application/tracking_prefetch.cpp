#include "tracking_prefetch.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/playback_cache.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <exception>
#include <optional>
#include <stdexcept>
#include <thread>
namespace vecto::core {
namespace {
constexpr std::uint64_t kRingBytes = 64ULL << 20; // decoded frames held ahead of the analysis
constexpr std::size_t kRingFrames = 6;
bool contains(const ImagePixels& frame, double time) {
  return frame.source_frame && time + 1e-6 >= frame.source_frame->seconds() && time + 1e-6 < frame.source_frame->end_seconds();
}
// The request that follows `frame` in a direction: its end going forward, half
// a time-base tick before its start going backward (the tracking job's requests).
double following(const SourceFrameId& frame, int direction) {
  return direction > 0 ? frame.end_seconds() : frame.seconds() - .5 * double(frame.time_base_num) / frame.time_base_den;
}
class PrefetchReader final : public VideoFrameReader {
 public:
  PrefetchReader(std::shared_ptr<VideoFrameReader> reader, PlaybackCpuLease lease, std::stop_token stop)
      : reader_(std::move(reader)), lease_(std::move(lease)), stop_(stop), worker_([this](std::stop_token own) { run(own); }) {}
  ~PrefetchReader() override {
    // Under the mutex: the worker either sees the stop in its predicate or is already
    // waiting, so the notification cannot fall between its check and its wait.
    { const std::lock_guard lock(mutex_); worker_.request_stop(); }
    wake_.notify_all();
  }
  std::shared_ptr<const ImagePixels> frame(double time) override {
    std::unique_lock lock(mutex_);
    for (;;) {
      // Frames the caller has moved past are dropped; the following ones stay queued.
      while (!ring_.empty() && (direction_ > 0 ? ring_.front()->source_frame->end_seconds() <= time + 1e-6 :
                                                 ring_.front()->source_frame->seconds() > time + 1e-6)) ring_.pop_front();
      if (!ring_.empty() && contains(*ring_.front(), time)) {
        auto result = std::move(ring_.front()); ring_.pop_front();
        remember(*result->source_frame); wake_.notify_all();
        return result;
      }
      // The worker is (or is about to be) decoding exactly this request.
      if (ahead_ && (*ahead_ == time || (decoding_ && *decoding_ == time))) { done_.wait(lock); continue; }
      break;
    }
    // Any other request: stop decoding ahead, then decode it here.
    const int direction = last_end_ && *last_end_ == time ? 1 : last_back_ && *last_back_ == time ? -1 : 0;
    ahead_.reset(); ring_.clear(); ++generation_;
    done_.wait(lock, [this] { return !decoding_; });
    owner_ = true;
    lock.unlock();
    std::shared_ptr<const ImagePixels> result;
    try { result = reader_->frame(time); } catch (...) { lock.lock(); owner_ = false; throw; }
    lock.lock(); owner_ = false;
    last_end_.reset(); last_back_.reset();
    if (result && result->source_frame) {
      remember(*result->source_frame);
      if (direction && capacity(*result)) {
        direction_ = direction; ahead_ = following(*result->source_frame, direction);
        last_pts_ = result->source_frame->pts; wake_.notify_all();
      }
    }
    return result;
  }
 private:
  void remember(const SourceFrameId& frame) { last_end_ = following(frame, 1); last_back_ = following(frame, -1); }
  // Ring slots for frames of this size, reserved once from the shared RAM ledger.
  bool capacity(const ImagePixels& frame) {
    if (slots_ || !reservable_) return slots_ != 0;
    reservable_ = false;
    const auto bytes = std::max<std::uint64_t>(1, image_pixel_bytes(frame));
    const auto slots = std::clamp<std::uint64_t>(kRingBytes / bytes, 1, kRingFrames);
    if ((memory_ = PlaybackCache::instance().reserve(slots * bytes))) slots_ = std::size_t(slots);
    return slots_ != 0;
  }
  void run(std::stop_token own) {
    std::unique_lock lock(mutex_);
    for (;;) {
      wake_.wait(lock, [&] { return own.stop_requested() || stop_.stop_requested() || (ahead_ && !owner_ && ring_.size() < slots_); });
      if (own.stop_requested() || stop_.stop_requested()) { ahead_.reset(); done_.notify_all(); return; }
      const double target = *ahead_;
      const auto generation = generation_;
      decoding_ = target;
      lock.unlock();
      std::shared_ptr<const ImagePixels> frame;
      try { frame = reader_->frame(target); } catch (...) { frame.reset(); }
      lock.lock();
      decoding_.reset();
      if (generation == generation_ && ahead_ && *ahead_ == target) {
        // A failure or the decoder's held last frame ends decoding ahead; the
        // caller's own request then reproduces the reader's exact answer.
        if (!frame || !frame->source_frame || frame->source_frame->pts == last_pts_) ahead_.reset();
        else {
          last_pts_ = frame->source_frame->pts;
          const auto next = following(*frame->source_frame, direction_);
          ring_.push_back(std::move(frame));
          if (direction_ > 0 ? next > target : next < target && next >= 0) ahead_ = next; else ahead_.reset();
        }
      }
      done_.notify_all();
    }
  }
  std::shared_ptr<VideoFrameReader> reader_;
  PlaybackCpuLease lease_;
  std::stop_token stop_;
  std::mutex mutex_;
  std::condition_variable_any wake_, done_;
  std::deque<std::shared_ptr<const ImagePixels>> ring_;
  std::optional<double> ahead_, decoding_, last_end_, last_back_;
  int direction_{1};
  std::int64_t last_pts_{};
  std::uint64_t generation_{};
  std::shared_ptr<void> memory_;
  std::size_t slots_{};
  bool reservable_{true}, owner_{};
  std::jthread worker_; // last: joins before the state it uses is destroyed
};
class ScheduledReader final : public ScheduledFrames {
  static constexpr int kRetries = 40;
 public:
  ScheduledReader(std::shared_ptr<VideoFrameReader> reader, std::vector<double> times, std::stop_token stop, std::uint64_t ring_bytes,
                  std::size_t max_slots, PlaybackCpuLease lease)
      : reader_(std::move(reader)), times_(std::move(times)), stop_(stop), ring_limit_(ring_bytes), max_slots_(std::max<std::size_t>(1, max_slots)),
        lease_(std::move(lease)) {
    if (lease_.count) worker_ = std::jthread([this](std::stop_token own) { run(own); });
  }
  // The worker's waits observe its own stop token: the jthread's destructor wakes and joins it.
  ~ScheduledReader() override = default;
  std::shared_ptr<const ImagePixels> next() override {
    if (!worker_.joinable()) return taken_ < times_.size() && !stop_.stop_requested() ? reader_->frame(times_[taken_++]) : nullptr;
    std::unique_lock lock(mutex_);
    // A stop request wakes the wait (and ends the worker); the caller then sees null.
    changed_.wait(lock, stop_, [this] { return !ring_.empty() || failure_ || ended_; });
    if (!ring_.empty()) {
      auto frame = std::move(ring_.front()); ring_.pop_front(); ++taken_;
      changed_.notify_all();
      return frame;
    }
    if (failure_) std::rethrow_exception(failure_);
    return nullptr;
  }
  std::uint64_t ring_bytes() const override { const std::lock_guard lock(mutex_); return reserved_; }
 private:
  void run(std::stop_token own) {
    for (std::size_t at = 0; at < times_.size(); ++at) {
      {
        std::unique_lock lock(mutex_);
        if (!changed_.wait(lock, own, [&] { return stop_.stop_requested() || ring_.size() < slots_ || !slots_; })) return;
        if (stop_.stop_requested()) { ended_ = true; changed_.notify_all(); return; }
      }
      std::shared_ptr<const ImagePixels> frame;
      // A refusal can be transient (the process's decoded-frame budget, shared with playback): retried for
      // up to two seconds before it ends the schedule.
      for (int attempt = 0; !frame; ++attempt) {
        try {
          frame = reader_->frame(times_[at]);
          if (!frame) throw std::runtime_error("The clip stopped decoding");
        } catch (...) {
          std::unique_lock lock(mutex_);
          if (attempt < kRetries && !stop_.stop_requested() && !own.stop_requested()) {
            changed_.wait_for(lock, own, std::chrono::milliseconds(50), [&] { return stop_.stop_requested(); });
            if (!stop_.stop_requested() && !own.stop_requested()) continue;
          }
          failure_ = std::current_exception();
          changed_.notify_all();
          return;
        }
      }
      const std::lock_guard lock(mutex_);
      if (!slots_) {
        // The ring's slots for frames of this size, reserved once; without a reservation one frame at a time.
        const auto bytes = std::max<std::uint64_t>(1, image_pixel_bytes(*frame));
        const auto slots = std::clamp<std::uint64_t>(ring_limit_ / bytes, 1, max_slots_);
        if ((memory_ = PlaybackCache::instance().reserve(slots * bytes))) { slots_ = std::size_t(slots); reserved_ = slots * bytes; }
        else slots_ = 1;
      }
      ring_.push_back(std::move(frame));
      changed_.notify_all();
    }
    const std::lock_guard lock(mutex_);
    ended_ = true;
    changed_.notify_all();
  }
  std::shared_ptr<VideoFrameReader> reader_;
  std::vector<double> times_;
  std::stop_token stop_;
  std::uint64_t ring_limit_;
  std::size_t max_slots_;
  PlaybackCpuLease lease_;
  mutable std::mutex mutex_;
  std::condition_variable_any changed_;
  std::deque<std::shared_ptr<const ImagePixels>> ring_;
  std::exception_ptr failure_;
  std::shared_ptr<void> memory_;
  std::uint64_t reserved_{};
  std::size_t slots_{}, taken_{};
  bool ended_{};
  std::jthread worker_; // last: joins before the state it uses is destroyed
};
} // namespace
std::unique_ptr<ScheduledFrames> schedule_analysis_frames(std::shared_ptr<VideoFrameReader> reader, std::vector<double> times, std::stop_token stop,
                                                          std::uint64_t ring_bytes, std::size_t max_slots) {
  if (!reader) return nullptr;
  return std::make_unique<ScheduledReader>(std::move(reader), std::move(times), stop, ring_bytes, max_slots,
                                           PlaybackCache::instance().reserve_cpus(1));
}
std::shared_ptr<VideoFrameReader> prefetch_analysis_frames(std::shared_ptr<VideoFrameReader> reader, std::stop_token stop) {
  if (!reader) return reader;
  auto lease = PlaybackCache::instance().reserve_cpus(1);
  if (!lease.count) return reader;
  return std::make_shared<PrefetchReader>(std::move(reader), std::move(lease), stop);
}
} // namespace vecto::core
