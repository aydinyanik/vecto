#pragma once
#include "vecto/core/evaluator.hpp"
namespace vecto::core {
// Motion belongs to the directly filtered video, in centered image-local coordinates.
void bind_crosshatch_motion(const EvalContext&, const Document&, Uuid,
    std::vector<EvaluatedStyleProgram>&);
} // namespace vecto::core
