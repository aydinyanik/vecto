#pragma once
#include "vecto/core/evaluator.hpp"
namespace vecto::core {
[[nodiscard]] std::vector<DrawItem> evaluate_circle_packing(const EvalContext& eval, const Document&,
    const GenerateModifierIntent&, const Uuid& owner, AffineTransform world,
    const std::vector<DrawItem>& sources, const GeometryReferenceResolver&, const AppearanceProbeResolver&, double time_seconds,
    const SoundAudioResolver&, std::optional<EvaluationWarning>&,
    std::shared_ptr<struct CirclePackingCache>&);
}
