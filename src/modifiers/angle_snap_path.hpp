#pragma once

#include "vecto/core/evaluator.hpp"

namespace vecto::core {

[[nodiscard]] BendEvaluationResult evaluate_angle_snap_path(
    const std::shared_ptr<const CanonicalPath>& input, const BendIntent& intent,
    const BendEvaluationContext& context);

}  // namespace vecto::core
