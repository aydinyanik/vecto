#pragma once
#include "vecto/core/evaluator.hpp"
namespace vecto::core {
void bind_slice_effects(const EvalContext&, const Document&, std::vector<EvaluatedStyleProgram>&,
    Rect owner_bounds, AffineTransform owner_inverse);
} // namespace vecto::core
