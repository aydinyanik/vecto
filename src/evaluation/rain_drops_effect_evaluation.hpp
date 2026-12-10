#pragma once

#include "vecto/core/evaluator.hpp"

namespace vecto::core {
// Binds the water of every enabled Rain Drops FX for the current frame. The
// simulation replays from the playback start (minus Pre-Roll) with animated
// values and Fields sampled at each moment, and keeps bounded checkpoints, so
// any frame gives the same result however it is reached. While a value is being
// dragged (interactive quality) a changed setting replays only the last moments
// from the previous history; the exact history follows when the drag ends.
void bind_rain_drops_effects(const EvalContext&, const Document&, std::vector<EvaluatedStyleProgram>&,
    Rect owner_bounds, AffineTransform owner_inverse, const Uuid& owner, const TimelineIntent&, EvaluationQuality);
} // namespace vecto::core
