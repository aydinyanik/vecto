#pragma once
#include "vecto/core/evaluator.hpp"
#include "effector_field_evaluator.hpp"

namespace vecto::core {
std::vector<DrawItem> evaluate_image_trace(const EvalContext& eval, const Document&, const GenerateModifierIntent&,
    const Uuid& owner, AffineTransform world, std::span<const DrawItem> sources, const AppearanceProbeResolver&, double time_seconds,
    const SoundAudioResolver&, const AppearanceProbeRenderer&, EvaluationQuality, EvaluationMetrics&, std::optional<EvaluationWarning>&,
    std::shared_ptr<struct ImageTraceEvaluationCache>&);
} // namespace vecto::core
