#pragma once
// Destroys playback cache values that a session drops in bulk (an edit invalidates every frame it
// cached) on a thread of its own. Destroying them frees their memory: a page-backed RAM-tier frame or
// decoded video frame is unmapped per frame (about 0.5 ms each), so a filled range costs tens of
// milliseconds, and the thread that drops them is the evaluation of the edit, which the edit's
// interactive frame waits for.
// Until the values are destroyed, eviction counts their ledger bytes (the bytes passed to retire()) as
// room being made, as it does for releases that a render thread defers: a request that needs them waits
// for them (it is refused meanwhile) instead of evicting valid frames while a dropped range is freed.
#include "vecto/core/playback_cache.hpp"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <stop_token>
#include <thread>
#include <vector>

namespace vecto::core {
class PlaybackCacheRelease final {
 public:
  // `owner`: the cache lock. Exclusively owned values return their ledger charges under it and free
  // their memory after it, so flush() never meets a half-released value. Shared values keep their
  // payload ownership intact: the renderer must remain responsible for releasing its GPU images.
  explicit PlaybackCacheRelease(std::recursive_mutex& owner);
  // Destroys what is still queued, then stops.
  ~PlaybackCacheRelease();
  PlaybackCacheRelease(const PlaybackCacheRelease&) = delete;
  PlaybackCacheRelease& operator=(const PlaybackCacheRelease&) = delete;
  // Queues `value` for destruction; `ram` / `gpu` are the ledger bytes its release frees.
  void retire(PlaybackValue value, std::uint64_t ram, std::uint64_t gpu);
  // Ledger bytes of queued values, counted as room being made until they are destroyed.
  [[nodiscard]] std::uint64_t ram() const noexcept { return ram_.load(); }
  [[nodiscard]] std::uint64_t gpu() const noexcept { return gpu_.load(); }
  // Destroys every queued value on the calling thread (Clear frees before it returns). Takes `owner`.
  void flush();

 private:
  struct Retired { PlaybackValue value; std::uint64_t ram{}, gpu{}; };
  void run(std::stop_token);
  void destroy(std::vector<Retired>&) noexcept;
  std::recursive_mutex& owner_;
  std::mutex mutex_;  // after owner_ in the lock order
  std::condition_variable_any wake_;
  std::vector<Retired> queue_;
  std::atomic<std::uint64_t> ram_{}, gpu_{};
  std::jthread thread_;  // last: starts after, and stops before, the members it uses
};
} // namespace vecto::core
