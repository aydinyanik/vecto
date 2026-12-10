#pragma once

#include "vecto/core/canonical_path.hpp"

#include <array>
#include <atomic>
#include <bit>
#include <memory>
#include <mutex>
#include <utility>

namespace vecto::core::geometry_detail {

// Recycle only released element storage, never a published path or its metadata.
// Sixteen fixed lanes retain at most 512 buffers and 16 MiB in total.
class BendPathStorage final {
 public:
  static constexpr std::size_t lane_count = 16;
  static constexpr std::size_t lane_budget = 1024 * 1024;

  std::vector<PathElement> acquire(std::size_t index, std::size_t minimum) {
    auto& lane = lanes_[index];
    std::lock_guard lock(lane.mutex);
    if (!lane.count) return {};
    std::size_t best{};
    for (std::size_t i = 1; i < lane.count; ++i) {
      const auto capacity = lane.buffers[i].capacity();
      const auto selected = lane.buffers[best].capacity();
      if ((capacity >= minimum && (selected < minimum || capacity < selected)) ||
          (selected < minimum && capacity > selected)) best = i;
    }
    auto result = std::move(lane.buffers[best]);
    if (best != --lane.count) lane.buffers[best] = std::move(lane.buffers[lane.count]);
    lane.bytes -= result.capacity() * sizeof(PathElement);
    return result;
  }

  void release(std::size_t index, std::vector<PathElement> elements) noexcept {
    const auto bytes = elements.capacity() * sizeof(PathElement);
    if (!bytes || bytes > lane_budget) return;
    elements.clear();
    auto& lane = lanes_[index];
    std::lock_guard lock(lane.mutex);
    if (lane.count == lane.buffers.size() || bytes > lane_budget - lane.bytes) return;
    lane.buffers[lane.count++] = std::move(elements);
    lane.bytes += bytes;
  }

 private:
  struct Lane final {
    std::mutex mutex;
    std::array<std::vector<PathElement>, 32> buffers;
    std::size_t count{}, bytes{};
  };
  std::array<Lane, lane_count> lanes_;
};

struct BendPathLease final {
  std::shared_ptr<BendPathStorage> storage;
  std::size_t lane{};
  CanonicalPath path;

  BendPathLease(std::shared_ptr<BendPathStorage> pool, std::size_t index,
                std::size_t minimum) : storage(std::move(pool)), lane(index) {
    path.elements = storage->acquire(lane, minimum);
  }
  ~BendPathLease() { storage->release(lane, std::move(path.elements)); }
};

// Per-thread emission buffer: the flattened size is known only after subdivision,
// so emit here and publish one exactly sized copy instead of regrowing the output.
// Taking the buffer keeps nested use correct; oversized buffers are not kept.
class BendElementScratch final {
 public:
  static constexpr std::size_t retained_budget = 4 * 1024 * 1024;
  std::vector<PathElement> elements;

  BendElementScratch() : elements(std::exchange(cache(), {})) { elements.clear(); }
  ~BendElementScratch() {
    if (elements.capacity() * sizeof(PathElement) <= retained_budget)
      cache() = std::move(elements);
  }
  BendElementScratch(const BendElementScratch&) = delete;
  BendElementScratch& operator=(const BendElementScratch&) = delete;

 private:
  static std::vector<PathElement>& cache() {
    static thread_local std::vector<PathElement> buffer;
    return buffer;
  }
};

// Four capacity classes per doubling (at most 25% slack): a released buffer then
// fits the next evaluation's slightly different subdivision count.
[[nodiscard]] inline std::size_t bend_capacity_class(std::size_t size) noexcept {
  if (size <= 16) return 16;
  const auto step = std::bit_floor(size) / 4;
  return (size + step - 1) / step * step;
}

inline std::shared_ptr<CanonicalPath> acquire_bend_path(std::size_t minimum) {
  static const auto storage = std::make_shared<BendPathStorage>();
  static std::atomic<std::size_t> next_lane{};
  static thread_local const auto lane =
      next_lane.fetch_add(1, std::memory_order_relaxed) % BendPathStorage::lane_count;
  auto lease = std::make_shared<BendPathLease>(storage, lane, minimum);
  auto* path = &lease->path;
  return {std::move(lease), path};
}

}  // namespace vecto::core::geometry_detail
