#pragma once

#include "vecto/core/document_value_types.hpp"
#include <utility>

namespace vecto::core {
// Approximate two adjoining local-space cubics by one, preserving endpoint tangents.
// Exact subdivision recovery is handled by the caller before this fallback.
[[nodiscard]] std::pair<Point, Point> fit_deleted_point_cubic(
    Point start, Point left1, Point left2, Point removed,
    Point right1, Point right2, Point end);
} // namespace vecto::core
