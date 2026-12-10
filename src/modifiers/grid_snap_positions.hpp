#pragma once
#include "vecto/core/document_primitives.hpp"
#include <unordered_map>

namespace vecto::core {
struct GridSnapPositionHash final {
  std::size_t operator()(Point point) const noexcept {
    const auto x = std::hash<double>{}(point.x), y = std::hash<double>{}(point.y);
    return x ^ (y + 0x9e3779b9 + (x << 6) + (x >> 2));
  }
};
// Exact evaluated positions: partially influenced points only fuse if coincident.
using GridSnapPositions = std::unordered_map<Point, std::size_t, GridSnapPositionHash>;
}  // namespace vecto::core
