#pragma once
#include "vecto/core/evaluator.hpp"
#include "effector_field_evaluator.hpp"
#include "cloner_time_offset.hpp"

namespace vecto::core {
struct AutomataEvaluationState;
std::vector<DrawItem> evaluate_cloner(
    const EvalContext& eval, const Document& document, const GenerateModifierIntent& cloner,
    const Uuid& owner, AffineTransform cloner_matrix,
    AffineTransform cloner_inverse, std::vector<DrawItem> sources,
    EvaluationMetrics& update, std::optional<EvaluationWarning>& nonfatal_warning, const PointSourceResolver& points, const GeometryReferenceResolver& geometry, const AppearanceProbeResolver& probe, double time_seconds, const SoundAudioResolver& audio, EvaluatedOccurrences* occurrences,
    std::span<const EvaluatedOccurrences> source_occurrences, const TimeShiftedSourceResolver& time_shifted = {}, AutomataEvaluationState* automata = nullptr);
}  // namespace vecto::core
