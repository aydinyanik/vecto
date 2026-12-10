#pragma once
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
// Per evaluated frame: gives each FX Baker with a valid stored frame its handle and
// marks every entry above it baked_bypass, so neither temporal binding nor drawing
// does upstream work. A frame without a valid bake keeps the live stack. Recomputed
// on every frame, also for items reused from an earlier evaluation.
void bind_fx_bakes(const Document& authored, double frame, EvaluatedScene& scene);
} // namespace vecto::core
