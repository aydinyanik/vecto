#pragma once

#include "vecto/geometry/generate.hpp"

namespace vecto::geometry {

[[nodiscard]] GenerateResult evaluate_cross_cut(
    const std::vector<core::CanonicalPath>& input,
    const core::GenerateModifierIntent& intent,
    std::size_t max_output_segments,
    const GenerateEvaluationContext& context);

}  // namespace vecto::geometry
