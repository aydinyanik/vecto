#pragma once
#include "vecto/core/evaluator.hpp"
namespace vecto::core {
// All contours resolve to owner coordinates; FX layers pass the artboard rectangle.
void bind_vignette_effects(const EvalContext&, const Document&, std::vector<EvaluatedStyleProgram>&,
    Rect bounds, std::shared_ptr<const CanonicalPath> input, AffineTransform owner_inverse,
    EvaluationQuality);
}
