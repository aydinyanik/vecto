#include "playback_cache_release.hpp"
#include "playback_cache_internal.hpp"
#include <utility>

namespace vecto::core {
PlaybackCacheRelease::PlaybackCacheRelease(std::recursive_mutex& owner)
    : owner_(owner), thread_([this](std::stop_token stop) { run(stop); }) {}
PlaybackCacheRelease::~PlaybackCacheRelease() = default;  // thread_ drains the queue before it stops
void PlaybackCacheRelease::retire(PlaybackValue value, std::uint64_t ram, std::uint64_t gpu) {
  {
    std::lock_guard lock(mutex_);
    // Credited before the value can be destroyed, so the credit never outlives its charges.
    ram_ += ram; gpu_ += gpu;
    queue_.push_back({std::move(value), ram, gpu});
  }
  wake_.notify_one();
}
void PlaybackCacheRelease::destroy(std::vector<Retired>& values) noexcept {
  for (auto& retired : values) {
    retired.value.reset();  // returns its ledger charges
    ram_ -= retired.ram; gpu_ -= retired.gpu;
  }
  values.clear();
}
void PlaybackCacheRelease::flush() {
  std::lock_guard owner(owner_);  // the thread destroys only under owner_: nothing of it is in flight
  std::vector<Retired> values;
  { std::lock_guard lock(mutex_); values = std::exchange(queue_, {}); }
  destroy(values);
}
void PlaybackCacheRelease::run(std::stop_token stop) {
  for (;;) {
    {
      std::unique_lock lock(mutex_);
      // Queued values are destroyed even when stopping (the destructor waits for them).
      if (!wake_.wait(lock, stop, [this] { return !queue_.empty(); })) return;
    }
    // An exclusively owned value returns its ledger charges under the cache lock and frees its memory after it.
    std::shared_ptr<const void> payload;
    {
      std::lock_guard owner(owner_);
      std::vector<Retired> one;
      {
        std::lock_guard lock(mutex_);
        if (queue_.empty()) continue;  // flushed meanwhile
        one.push_back(std::move(queue_.back())); queue_.pop_back();
      }
      // Renderer-owned GPU images must stay with their shared value. A separate payload reference could
      // outlive the renderer's last value reference and destroy the image on this thread instead.
      if (one.front().value.use_count() == 1) payload = one.front().value->payload;
      destroy(one);
    }
    payload.reset();
  }
}
// A session's frames go to the release thread instead of being freed by the caller.
void PlaybackCache::Impl::retire_session(std::uint64_t id) {
  std::erase_if(entries, [&](auto& entry) {
    if (entry.second.value->frame.session_id != id) return false;
    release.retire(std::move(entry.second.value), entry.second.ram_bytes, entry.second.gpu_bytes);
    return true;
  });
}
} // namespace vecto::core
