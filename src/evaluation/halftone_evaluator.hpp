#pragma once
#include "vecto/core/evaluator.hpp"
#include "cloner_placement_evaluator.hpp"
namespace vecto::core {
[[nodiscard]] std::vector<DrawItem> evaluate_halftone(const EvalContext& eval, const Document&, const GenerateModifierIntent&,
    const Uuid& owner, AffineTransform world, const GeometryReferenceResolver&,
    const AppearanceProbeResolver& source_probe, const AppearanceProbeResolver& effector_probe, double time_seconds, const SoundAudioResolver&,
    std::optional<EvaluationWarning>&, std::shared_ptr<struct HalftoneEvaluationCache>&);
}
