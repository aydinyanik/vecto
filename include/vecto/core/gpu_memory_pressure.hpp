#pragma once

#include <cstdint>
#include <functional>
#include <mutex>

namespace vecto::core {

// Process-wide GPU memory pressure, fed once a second with the driver's live
// budget (VK_EXT_memory_budget; it shrinks when other applications or other
// Vecto instances use the GPU). Vecto never runs the GPU out of memory: 3D and
// particle memory only grows into free space above `resume_free`. When free
// memory still falls below `pause_free`, canvases first evict cached frames
// farthest from the playhead until free memory would be back above
// `resume_free`, and drop all rebuildable GPU caches only if they are still
// waiting 3 s later. While waiting, playback cache filling, 3D and particle
// work pause and the status bar says so, until free memory is back above
// `resume_free`. Preview quality is never lowered for memory.
struct GpuMemoryReading {
  std::uint64_t budget{};  // Bytes the driver lets this process use now (0: unknown).
  std::uint64_t usage{};   // Bytes this process uses.
};

struct GpuMemoryStatus {
  bool known{};             // A driver budget has been read.
  bool waiting{};           // Heavy GPU work is paused until memory frees up.
  // The largest budget seen. The budget itself shrinks while other processes hold memory.
  std::uint64_t peak_budget{};
  std::uint64_t free{};     // budget - usage.
  std::uint64_t pause_free{}, resume_free{};
  std::uint64_t episode{};  // Increments each time waiting starts.
  // How far the device's 3D/particle ledger may grow beyond what it holds:
  // free memory above resume_free, and nothing while waiting.
  std::uint64_t growth_allowance{};
};

// Free memory the playback cache keeps for other applications and transient
// multi-pass effect targets: the larger of 2 GiB or an eighth of the budget.
[[nodiscard]] std::uint64_t gpu_cache_reserve(std::uint64_t budget) noexcept;

class GpuMemoryPressure final {
 public:
  [[nodiscard]] static GpuMemoryPressure& instance();
  // Thread-safe. A zero budget (driver without a memory budget) never waits.
  // Each update hands growth_allowance to the follower (outside the lock).
  GpuMemoryStatus update(GpuMemoryReading reading);
  [[nodiscard]] GpuMemoryStatus status() const;
  // The GPU device's 3D/particle ledger caps its growth with this (one follower).
  void follow_growth(std::function<void(std::uint64_t growth_allowance)> follower);

 private:
  mutable std::mutex mutex_;
  GpuMemoryStatus status_;
  std::function<void(std::uint64_t)> follower_;
};

}  // namespace vecto::core
