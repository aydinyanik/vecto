#pragma once

#include "vecto/core/document.hpp"
#include <memory>

namespace vecto::core {
// Disposable editor session state. Never part of Document or history snapshots.
struct MotionAuditionState final {
  Document candidate{false};
  std::uint64_t source_revision{}, session{};
  Uuid artboard;
  std::vector<TrackKeyRef> keys;
  std::vector<Uuid> tracks, owners;
  std::optional<TrackKeyRef> primary;
  std::vector<MotionKeyTarget> targets;
  std::int32_t original_frame{}, start{}, end{};
  bool was_playing{};
  double fps{30};
};
}  // namespace vecto::core
