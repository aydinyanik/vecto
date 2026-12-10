#pragma once
#include "vecto/core/document_primitives.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace vecto::core {
class PaintFieldGrid;

// Delta Mush of one Weighted part (Mancewicz et al. 2014) on a coarse grid over
// its rest weight region. The skinned and the rest grid are smoothed alike, only
// through nodes the part's artwork covers, so motion never jumps a gap; the rest
// detail that smoothing removes, held in each node's local frame, returns on the
// smoothed skinned grid. The field stores the result as a correction to the
// skinned position: a rest point adds the interpolated correction to its own
// exact skinned position, so where skinning is already smooth nothing changes.
struct RigMushField final {
  Point origin{};
  double cell{1};
  std::int32_t columns{}, rows{};
  std::vector<Point> correction;  // row-major
  [[nodiscard]] Point sample(Point rest) const noexcept;
};

// Smooths about `radius` across. `coverage` (empty: everywhere) limits the
// smoothing; `skin` maps a rest point to its skinned position. Null when
// `domain` is empty or not finite.
[[nodiscard]] std::shared_ptr<const RigMushField> build_rig_mush_field(Rect domain, double radius,
                                                                       const PaintFieldGrid& coverage,
                                                                       const std::function<Point(Point)>& skin);
}  // namespace vecto::core
