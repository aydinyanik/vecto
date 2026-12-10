#pragma once

#include "vecto/geometry/generate.hpp"

namespace vecto::geometry {
// Bezier Handles: Lines (tertiary), Handles (secondary) and Anchors (primary) of the
// input curves, in that paint order, as one path per non-empty part. Quadratic
// segments are elevated to cubics first. A side without a handle (a line segment or a
// handle on its anchor) draws neither line nor handle marker. Anchors the Input leaves
// unselected (context.input_held) draw nothing. Sizes and lengths are modifier-local.
[[nodiscard]] GenerateResult evaluate_bezier_handles(const std::vector<core::CanonicalPath>& input,
    const core::BezierHandlesIntent& intent, std::size_t max_segments, const GenerateEvaluationContext& context);
}  // namespace vecto::geometry
