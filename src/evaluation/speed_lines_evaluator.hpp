#pragma once
#include "vecto/core/evaluator.hpp"
#include "cloner_placement_evaluator.hpp"
namespace vecto::core {
// Speed Lines generator: emits one filled vector shape per tapered line (plus
// the flash fills) inside its generator-local frame. Children are consumed as
// the Along Path guide; per-line Field targets sample the generator's Fields.
[[nodiscard]] std::vector<DrawItem> evaluate_speed_lines(const EvalContext& eval, const Document&,
    const GenerateModifierIntent&, const Uuid& owner, AffineTransform world, std::span<const DrawItem> children,
    double frame, double time_seconds, EvaluationQuality, const AppearanceProbeResolver& effector_probe,
    const SoundAudioResolver&, std::optional<EvaluationWarning>&);
}
