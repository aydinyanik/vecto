#pragma once

#include "vecto/core/canonical_path.hpp"
#include "vecto/core/evaluator.hpp"

#include <span>
#include <vector>

namespace vecto::geometry {

struct WidthVertex final { core::Point point{}; double half_width{}; };

// Region covered by a closed polyline stroked with per-vertex half widths that
// vary linearly along each edge. Unlike rendering coverage it is a few clean
// offset rings, cheap for path booleans: inner joins clip at the offset
// intersection or pivot through the vertex, so winding stays nonnegative, and
// stretches at or below `minimum_half_width` are removed rather than left as
// hairlines or degenerate slivers. Contours are for nonzero filling.
[[nodiscard]] std::vector<std::vector<core::Point>> variable_polyline_stroke(
    std::span<const WidthVertex> contour, core::StrokeJoin join, double miter_limit,
    double minimum_half_width);

}  // namespace vecto::geometry
