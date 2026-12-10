#pragma once
#include "automata_field_response.hpp"
#include "cloner_placement_evaluator.hpp"

namespace vecto::core {
struct EvalContext;
struct AutomataEvaluationState;
[[nodiscard]] std::shared_ptr<AutomataEvaluationState> make_automata_evaluation_state();
[[nodiscard]] std::shared_ptr<const AutomataSnapshot> evaluate_automata(const EvalContext&, const Document&,
    const GenerateModifierIntent&, const ClonerPlacementResult&, double seconds,
    AutomataEvaluationState&,
    std::optional<std::string>& warning);
}  // namespace vecto::core
