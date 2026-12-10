#pragma once

#include "vecto/geometry/generate.hpp"

namespace vecto::geometry {
[[nodiscard]] GenerateResult evaluate_vertex_bevel(const std::vector<core::CanonicalPath>& input,
    const core::VertexBevelIntent& intent, std::size_t max_segments, const GenerateEvaluationContext& context);
} // namespace vecto::geometry
