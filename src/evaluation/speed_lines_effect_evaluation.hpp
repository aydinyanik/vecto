#pragma once
#include "vecto/core/evaluator.hpp"
namespace vecto::core {
// Lays out every enabled Speed Lines FX for the current frame: Center Object
// and Guide Path resolve into owner coordinates, and per-line Field targets
// sample the FX's Field stack once per line (Index/Random use the line slot).
// `board` is the owning artboard: its frame (artboard units) reaches the owner through
// the board's transform, so a board moved off the world origin keeps its Artboard frame.
void bind_speed_lines_effects(const EvalContext&, const Document&, std::vector<EvaluatedStyleProgram>&,
    Rect owner_bounds, AffineTransform owner_inverse, const ArtboardIntent* board, double fps, EvaluationQuality);
} // namespace vecto::core
