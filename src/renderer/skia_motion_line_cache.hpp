#pragma once

#include "vecto/core/evaluator.hpp"
#include "vecto/core/motion_path.hpp"
#include "include/core/SkPath.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::renderer {

struct PreparedMotionLine final {
  SkPath path;
  std::uint64_t segments{}, chunks{}, straight_chunks{};
};

// Presenter-owned, UI/render-thread-only CPU cache. Never selects a trajectory:
// callers may look up only immutable paths already present in the current overlay.
class MotionLineCache final {
 public:
  static constexpr std::size_t kMaxEntries = 64;
  static constexpr std::size_t kMaxBytes = 4 * 1024 * 1024;

  void begin_frame(const core::CanvasProjection& projection) {
    if (!projection_ || projection_->scale != projection.scale ||
        projection_->offset != projection.offset ||
        projection_->device_scale != projection.device_scale) {
      entries_.clear();
      bytes_ = 0;
      projection_ = projection;
    }
    std::erase_if(entries_, [&](const Entry& entry) {
      if (!entry.source.expired()) return false;
      bytes_ -= entry.bytes;
      return true;
    });
  }

  [[nodiscard]] std::optional<PreparedMotionLine> find(
      const std::shared_ptr<const core::MotionPath>& source) {
    const auto found = std::ranges::find_if(entries_, [&](const Entry& entry) {
      // Locking also prevents a recycled address from matching an expired key.
      return entry.source.lock() == source;
    });
    if (found == entries_.end()) return std::nullopt;
    auto line = found->line;
    std::rotate(found, found + 1, entries_.end());
    return line;
  }

  void insert(const std::shared_ptr<const core::MotionPath>& source,
              const PreparedMotionLine& line) {
    const auto bytes = line.path.approximateBytesUsed() + sizeof(Entry);
    if (bytes > kMaxBytes) return;  // Oversized trajectories use the transient path.
    while (!entries_.empty() &&
        (entries_.size() >= kMaxEntries || bytes_ > kMaxBytes - bytes)) {
      bytes_ -= entries_.front().bytes;
      entries_.erase(entries_.begin());
    }
    entries_.push_back({source, line, bytes});
    bytes_ += bytes;
  }

  [[nodiscard]] std::size_t entries() const noexcept { return entries_.size(); }
  [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }

 private:
  struct Entry final {
    std::weak_ptr<const core::MotionPath> source;
    PreparedMotionLine line;
    std::size_t bytes{};
  };
  std::optional<core::CanvasProjection> projection_;
  std::vector<Entry> entries_;
  std::size_t bytes_{};
};

}  // namespace vecto::renderer
