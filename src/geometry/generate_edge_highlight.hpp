#pragma once
#include "vecto/geometry/generate.hpp"

namespace vecto::geometry {
[[nodiscard]] GenerateResult evaluate_edge_highlight(
    const std::vector<core::CanonicalPath>& input,
    const core::EdgeHighlightIntent& intent, std::size_t max_segments,
    const GenerateEvaluationContext& context);
}
