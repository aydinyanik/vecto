#pragma once
#include "node_graph_context.hpp"
#include "node_graph_pass.hpp"
#include "automata_field_response.hpp"
#include "cloner_placement_evaluator.hpp"
#include <functional>

namespace vecto::core::graph_engine {
// A Cloner node whose Effectors input carries an Effector List: its placements run through the
// same Effector pipeline as a hierarchy Cloner (evaluate_cloner_effectors) in the list's
// workspace document. Output is graph-owner-local geometry, one copy per kept occurrence.
// An Automata node supplies its population snapshot for the configured intent and placements;
// null with `error` set fails the node.
using GraphAutomataSnapshot = std::function<std::shared_ptr<const AutomataSnapshot>(
    const GenerateModifierIntent&, const ClonerPlacementResult&, const Document& list, std::string& error)>;
[[nodiscard]] std::optional<GraphValue> evaluate_graph_cloner_effectors(GraphPass&, const Context&,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds,
    const GraphAutomataSnapshot& automata = {});
}
