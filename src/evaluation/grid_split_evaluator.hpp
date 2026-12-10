#pragma once

#include "vecto/geometry/generate.hpp"

namespace vecto::core {

[[nodiscard]] geometry::GenerateResult evaluate_grid_split(
    const std::vector<CanonicalPath>& paths, const GenerateModifierIntent& intent,
    const geometry::GenerateEvaluationContext& context, std::size_t segment_budget);

}  // namespace vecto::core
