#pragma once

#include "vecto/geometry/generate.hpp"

namespace vecto::geometry {

// Builds one aggregate convex boundary in modifier-local space. Exposed source
// Bezier intervals are emitted as exact De Casteljau subcurves; gaps between
// support contacts are straight hull edges.
[[nodiscard]] GenerateResult evaluate_convex_hull(
    const std::vector<core::CanonicalPath>& input,
    std::size_t max_output_segments,
    core::EvaluationQuality quality);

}  // namespace vecto::geometry
