#pragma once

#include "vecto/core/evaluator.hpp"

#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {

// Cuts the evaluated children of a Puzzle generator into jigsaw pieces
// (docs/features/generators.md, "Puzzle"). Every piece repeats the children's
// scene items under a shape clip of its outline, so images, text and live effects
// are cut exactly. Effectors assigned to the Puzzle move, rotate, scale and fade
// whole pieces about their centers. `world` is the generator's world matrix.
[[nodiscard]] std::vector<DrawItem> evaluate_puzzle(const EvalContext& eval, const Document& document,
    const GenerateModifierIntent& generator, const Uuid& owner, AffineTransform world,
    const std::vector<DrawItem>& children, const GeometryReferenceResolver& geometry,
    const AppearanceProbeResolver& probe, double time_seconds, const SoundAudioResolver& audio,
    EvaluationQuality quality, std::optional<EvaluationWarning>& warning,
    std::shared_ptr<struct PuzzleCache>& storage);

}  // namespace vecto::core
