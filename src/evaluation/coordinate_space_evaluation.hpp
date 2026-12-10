#pragma once
#include "vecto/core/evaluator.hpp"
namespace vecto::core {
void bind_coordinate_space_effects(const EvalContext&, const Document&,
    std::vector<EvaluatedStyleProgram>&, Rect, AffineTransform owner_inverse,
    EvaluationQuality, const DrawItem* image_owner = nullptr);
} // namespace vecto::core
