#pragma once
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
// Resolves each Halftone FX's glyph set (Characters outlines or Shape Set
// geometry, in unit cell space) and its cycling clock for this frame.
void bind_halftone_effects(const EvalContext&, const Document&, std::vector<EvaluatedStyleProgram>&, double fps,
    EvaluationQuality);
} // namespace vecto::core
