#pragma once
#include "vecto/core/playback_cache.hpp"
#include "playback_cache_release.hpp"
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vecto::core {
// Frames until looping forward playback from the playhead reaches `frame`. Outside
// a known loop, frames behind the playhead rank after every frame ahead of it.
inline double playback_distance(const PlaybackSession& session, double frame) {
  const auto playhead = session.current.frame;
  const double first = session.playback_first, last = session.playback_last;
  if (first <= last && frame >= first && frame < last + 1 && playhead >= first && playhead < last + 1) {
    const auto distance = frame - playhead;
    return distance < 0 ? distance + (last - first + 1) : distance;
  }
  return frame >= playhead ? frame - playhead : 1e9 + (playhead - frame);
}
// The part of a frame's keys before its frame number: its session, source, storage epoch,
// evaluation and either the evaluation scale or, for Output Resolution frames, "output".
inline std::string playback_frame_key_prefix(const PlaybackFrameKey& frame, bool output_view = false) {
  return std::to_string(frame.session_id) + ":" + std::to_string(frame.source) + ":" + std::to_string(frame.storage) + ":" +
      frame.evaluation + ":" +
      (output_view ? std::string("output") : std::to_string(std::bit_cast<std::uint64_t>(frame.view_scale))) + ":";
}
struct PlaybackCache::Impl final {
  struct Ledger { std::uint64_t bytes{}; std::size_t references{}; bool gpu{}; };
  // gpu: the entry charges device memory (e.g. a scene holding GPU video planes),
  // so GPU pressure may evict it like rendered frame and effect images. The byte
  // totals let eviction count a release that its owning render thread defers.
  struct Entry { PlaybackValue value; std::uint64_t use{}; bool gpu{}; std::uint64_t ram_bytes{}, gpu_bytes{}; };
  struct Ready {
    PlaybackFrameKey frame; std::vector<std::string> required;
    std::vector<std::weak_ptr<const PlaybackCacheValue>> resident;
    std::shared_ptr<void> accounting; bool full{}; bool complete{true};
    std::uint64_t attempt{}; // range generation of the render; retried by later ranges
  };
  struct DiskEntry { std::filesystem::path file; std::uint64_t bytes{}, raw{}, use{}; };
  mutable std::recursive_mutex mutex;
  // Disk reads share the I/O lock; writes, scans and clears take it exclusively.
  std::shared_mutex io_mutex;
  std::mutex queue_mutex;
  std::condition_variable_any wake;       // workers waiting for a job
  std::condition_variable_any core_wake;  // workers with a job waiting for a usable core
  std::chrono::steady_clock::time_point resume_background{};  // queue_mutex: interaction settle
  PlaybackCachePreferences preferences;
  PlaybackCacheMetrics metrics;
  std::unordered_map<std::string, Entry> entries;
  std::unordered_map<const void*, Ledger> ledger;
  std::unordered_map<std::uint64_t, std::weak_ptr<PlaybackSession>> sessions;
  std::unordered_map<std::string, Ready> ready;
  std::unordered_map<std::string, DiskEntry> disk;
  std::shared_ptr<void> disk_accounting;
  std::uint64_t disk_metadata{}, disk_allowance{};
  std::unordered_set<std::string> pending_reads;
  std::vector<PlaybackLocationUsage> usage;
  std::deque<std::function<void()>> urgent, background;
  std::vector<std::jthread> threads;
  std::atomic<unsigned> foreground{};
  unsigned running_jobs{}; // queue_mutex; each holds one core of CpuBudget::shared()
  std::atomic<unsigned> budget_waiting{}; // workers with a queued job waiting for a free core
  std::shared_ptr<void> budget_watch; // released before `wake` and the queues
  std::shared_ptr<void> memory_watch; // MemoryWatcher; released first
  std::atomic<std::uint64_t> disk_generation{1};
  std::string namespace_id;
  std::uint64_t sequence{};
  std::uint64_t gpu_available{};
  std::uint64_t held_burst_gpu{};  // highest recent allocation burst above the read usage
  unsigned held_burst_readings{};  // readings since held_burst_gpu was reached
  bool gpu_shared{};
  bool stopping{};
  void resolve_budgets();
  std::uint64_t give_back(std::uint64_t bytes);  // MemoryWatcher: lower the limit by `bytes`, returns what left
  // The canvas view a session shows (with its evaluation scale) and the views it left. An
  // entry keyed to a left view or scale is reached again only by returning to exactly that
  // zoom and pan: it is released instead of staying until the whole budget is full
  // (release_left_views).
  struct ViewHistory {
    std::vector<std::pair<std::string, double>> recent;
    std::vector<std::string> left;
  };
  std::unordered_map<std::uint64_t, ViewHistory> views;
  bool left_views_pending{};
  void note_view(std::uint64_t session, const std::string& view, double view_scale);
  void release_left_views();
  void trim();  // evict down to the current limits (budgets can shrink)
  // stale_only: evict only entries of stale sessions, views or publications (nothing still valid).
  bool make_room(std::uint64_t ram, std::uint64_t gpu, const PlaybackFrameKey* admitting = nullptr, bool stale_only = false);
  std::shared_ptr<void> account(std::vector<PlaybackAllocation>, bool scratch = false,
      const PlaybackFrameKey* admitting = nullptr, bool required_source = false);
  PlaybackCoverage coverage(const std::string& scene_key, const std::string& frame_key) const;
  void collect_ready();
  void scan_disk();
  void write_disk(const std::string&, const PlaybackFrameKey&, const PlaybackPixels&, std::uint64_t);
  std::shared_ptr<PlaybackPixels> read_disk(const std::string&, std::uint64_t);
  // Moves a session's entries to `release` (playback_cache_release.cpp). Under the mutex.
  void retire_session(std::uint64_t id);
  PlaybackCacheRelease release{mutex};  // last: drains while the ledger its values return to still exists
};
} // namespace vecto::core
