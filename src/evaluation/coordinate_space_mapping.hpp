#pragma once
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/coordinate_space.hpp"
#include <span>

namespace vecto::core {
struct CoordinateGuideSegment final { Point from, to; double start{}, length{}; };
struct CoordinateMapContext final {
  Rect frame;
  std::span<const CoordinateGuideSegment> guide;
  double guide_length{};
};
struct CoordinateMappedPoint final { Point position; double depth{}; };
// Input, guide and output positions are FX-owner-local. This function never
// samples a Field: consumers sample at original positions before calling it.
[[nodiscard]] CoordinateMappedPoint map_coordinate_space(Point original,
    const CoordinateSpaceSettings&, const CoordinateMapContext&) noexcept;
} // namespace vecto::core
