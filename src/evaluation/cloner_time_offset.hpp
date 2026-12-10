#pragma once
// Cloner Time Offset: members that lag behind (or run ahead of) the current frame use their
// sources as they evaluate at that frame. The Cloner, its layout and its Effectors stay at the
// current frame; only the source children (with the Cloner's child modifiers) are resampled.
#include "vecto/core/evaluator.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {

// A Cloner's sources evaluated at another frame, indexed as the current sources are.
struct TimeShiftedSources final {
  std::vector<DrawItem> items;
  std::vector<std::optional<AffineTransform>> root_matrices;  // per item: its source root's world
  AffineTransform cloner_inverse;  // the Cloner's world inverse at that frame
  std::vector<bool> unshifted;     // per source index: simulated, so members keep the current frame
};

struct TimeShiftedBuckets final {
  std::vector<std::shared_ptr<const TimeShiftedSources>> buckets;
  std::vector<std::int32_t> bucket_of;  // per requested delay; -1 uses the current sources
  std::optional<std::string> warning;
};

// `delays` in frames (positive: the member shows an earlier frame); `roots` per source index.
using TimeShiftedSourceResolver =
    std::function<TimeShiftedBuckets(std::span<const double> delays, std::span<const Uuid> roots)>;

// Set on a Time Offset lane while it walks the Cloner: the walk hands the Cloner's sources here
// instead of generating its members.
struct TimeOffsetCapture final {
  Uuid cloner;
  std::vector<DrawItem> items;
  bool reached{};
  void take(std::vector<DrawItem>& sources) { items = std::exchange(sources, {}); reached = true; }
};

}  // namespace vecto::core
