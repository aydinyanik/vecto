#pragma once
#include "vecto/core/canonical_path.hpp"
#include <memory>

namespace vecto::core {
// Disposable, owner-local windows. No selectable objects or authored fragments.
struct SliceRegion final {
  std::uint32_t id{};
  Point centroid;
  CanonicalPath boundary;
  friend bool operator==(const SliceRegion&, const SliceRegion&) = default;
};
struct SliceSample final {
  AffineTransform transform; // output owner-local position -> input owner-local position
  double opacity{1}, hue{}, saturation{1}, value{1};
  AffineTransform window_transform; // original window -> moved piece, Free Pieces only
  friend bool operator==(const SliceSample&, const SliceSample&) = default;
};
struct EvaluatedSlices final {
  std::shared_ptr<const std::vector<SliceRegion>> regions;
  std::vector<SliceSample> samples;
  Rect output_bounds; // owner-local moved-piece bounds; empty for fixed windows
  friend bool operator==(const EvaluatedSlices& a, const EvaluatedSlices& b) {
    return a.output_bounds == b.output_bounds && a.samples == b.samples && (a.regions == b.regions ||
        (a.regions && b.regions && *a.regions == *b.regions));
  }
};
} // namespace vecto::core
