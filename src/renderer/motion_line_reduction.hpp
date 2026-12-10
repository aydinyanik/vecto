#pragma once

#include "include/core/SkPoint.h"
#include <cmath>
#include <span>

namespace vecto::renderer::detail {

// Physical-pixel geometry only. Callers bound chunks to 64 segments and retain
// color/discontinuity/key boundaries. No trajectory samples are discarded.
inline bool motion_line_chunk_is_straight(std::span<const SkPoint> points) {
  if (points.size() < 3) return false;
  const double dx = points.back().x() - points.front().x();
  const double dy = points.back().y() - points.front().y();
  const double length_squared = dx * dx + dy * dy;
  if (!std::isfinite(length_squared) || length_squared <= 0.0) return false;
  double previous = 0.0;
  for (std::size_t i = 1; i + 1 < points.size(); ++i) {
    const double x = points[i].x() - points.front().x();
    const double y = points[i].y() - points.front().y();
    const double along = x * dx + y * dy;
    const double cross = x * dy - y * dx;
    // Monotonic projection preserves overshoots and collinear backtracking.
    if (!std::isfinite(along) || !std::isfinite(cross) || along < previous ||
        along > length_squared || cross * cross > 0.05 * 0.05 * length_squared)
      return false;
    previous = along;
  }
  return true;
}

}  // namespace vecto::renderer::detail
