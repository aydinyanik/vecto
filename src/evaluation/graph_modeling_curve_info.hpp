#pragma once
#include "vecto/geometry/path_gradient.hpp"

#include <cstddef>

namespace vecto::core {
// Facts about one anchor of an arc-length contour, in the contour's (owner-local) coordinates.
struct GraphAnchorInfo final {
  Point tangent, normal, in_handle, out_handle;
  double curvature{}, turn_angle{};
};

// Facts about one whole contour. An open contour is measured as if closed by its chord.
struct GraphShapeInfo final {
  double area{};
  Point centroid, bounds_min, bounds_max;
  bool clockwise{};
};

// `anchor` indexes the contour's anchors; `position` is that anchor's evaluated position.
[[nodiscard]] GraphAnchorInfo graph_anchor_info(const geometry::ArcLengthContour&, std::size_t anchor, Point position);
// `start` is the contour's first anchor, used when the contour has no segments.
[[nodiscard]] GraphShapeInfo graph_shape_info(const geometry::ArcLengthContour&, Point start);
} // namespace vecto::core
