#pragma once

#include "vecto/core/document_primitives.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

// Artboard-local constraint shared by authored sizing and positional snap queries.
[[nodiscard]] inline Point constrained_primitive_endpoint(Point start, Point end, bool line) {
  double dx = end.x - start.x, dy = end.y - start.y;
  if (line) {
    const double increment = std::acos(-1.0) * 0.25;
    const double angle = std::round(std::atan2(dy, dx) / increment) * increment;
    const double length = std::hypot(dx, dy);
    dx = std::cos(angle) * length; dy = std::sin(angle) * length;
  } else {
    const double extent = std::max(std::abs(dx), std::abs(dy));
    dx = std::copysign(extent, dx); dy = std::copysign(extent, dy);
  }
  return {start.x + dx, start.y + dy};
}

}  // namespace vecto::core
