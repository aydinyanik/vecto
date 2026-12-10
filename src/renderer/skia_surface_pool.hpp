#include "skia_working_color.hpp"
#pragma once

#include "skia_scene_draw.hpp"
#include "skia_adapter_conversions.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace vecto::renderer::detail {

// A cache-local pool for disposable offscreen surfaces. Raster surfaces are
// portable between raster canvases; accelerated surfaces remain scoped to the
// recording context that created them so resources never cross backend/context
// ownership, but are shared by every canvas (e.g. flip-chain buffer) of it.
class ReusableSurfacePool final {
 public:
  struct Lease final {
    sk_sp<SkSurface> surface;
    int width{};
    int height{};
    std::uintptr_t backend{};
    bool reused{};

    [[nodiscard]] std::size_t bytes() const noexcept {
      return static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 8U;
    }
  };

  explicit ReusableSurfacePool(std::size_t cache_budget)
      : byte_budget_(std::min<std::size_t>(cache_budget, 256U * 1024U)) {}

  [[nodiscard]] Lease acquire(SkCanvas& target, int requested_width,
                              int requested_height, SceneDrawMetrics& metrics) {
    const int width = capacity_dimension(requested_width);
    const int height = capacity_dimension(requested_height);
    const auto backend = backend_identity(target);
    auto matching = idle_.end();
    std::uint64_t oldest = std::numeric_limits<std::uint64_t>::max();
    for (auto entry = idle_.begin(); entry != idle_.end(); ++entry) {
      if (entry->lease.width == width && entry->lease.height == height &&
          entry->lease.backend == backend && entry->sequence < oldest) {
        matching = entry;
        oldest = entry->sequence;
      }
    }
    if (matching != idle_.end()) {
      Lease result = std::move(matching->lease);
      idle_bytes_ -= result.bytes();
      idle_.erase(matching);
      result.reused = true;
      ++metrics.retained_surface_pool_reuses;
      publish(metrics);
      return result;
    }
    auto surface = target.makeSurface(working_info(width, height));
    return {std::move(surface), width, height, backend, false};
  }

  void recycle(Lease lease, SceneDrawMetrics& metrics) {
    if (!lease.surface) return;
    const auto bytes = lease.bytes();
    if (bytes > byte_budget_) return;
    idle_bytes_ += bytes;
    idle_.push_back({std::move(lease), ++sequence_});
    while (idle_bytes_ > byte_budget_ || idle_.size() > kMaximumIdleSurfaces) {
      const auto victim = std::ranges::min_element(
          idle_, {}, [](const Idle& candidate) { return candidate.sequence; });
      if (victim == idle_.end()) break;
      idle_bytes_ -= victim->lease.bytes();
      idle_.erase(victim);
      ++metrics.retained_surface_pool_evictions;
    }
    publish(metrics);
  }

  void clear() noexcept {
    idle_.clear();
    idle_bytes_ = 0;
  }

  [[nodiscard]] std::size_t bytes() const noexcept { return idle_bytes_; }
  [[nodiscard]] std::size_t entries() const noexcept { return idle_.size(); }

  [[nodiscard]] static std::size_t capacity_bytes(int width, int height) noexcept {
    return static_cast<std::size_t>(capacity_dimension(width)) *
        static_cast<std::size_t>(capacity_dimension(height)) * 8U;
  }

  void publish(SceneDrawMetrics& metrics) const noexcept {
    metrics.retained_surface_pool_bytes = idle_bytes_;
    metrics.retained_surface_pool_entries = idle_.size();
  }

 private:
  struct Idle final {
    Lease lease;
    std::uint64_t sequence{};
  };

  static constexpr std::size_t kMaximumIdleSurfaces = 32;
  static constexpr int kDimensionQuantum = 16;

  static int capacity_dimension(int requested) noexcept {
    return std::min(1024, ((requested + kDimensionQuantum - 1) /
                           kDimensionQuantum) * kDimensionQuantum);
  }

  std::vector<Idle> idle_;
  std::size_t byte_budget_{};
  std::size_t idle_bytes_{};
  std::uint64_t sequence_{};
};

}  // namespace vecto::renderer::detail
