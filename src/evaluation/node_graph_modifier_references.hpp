#pragma once
#include "node_graph_context.hpp"
#include "node_graph_pass.hpp"

namespace vecto::core::graph_engine {
// Modifier nodes whose native kind reads a document object (graph_modifier_reference):
// the node's reference is resolved in the sampled document and the native entry point
// the hierarchy uses evaluates it. Output is graph-owner-local geometry.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_modifier_reference(GraphPass&, const Context&,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds, const GeometryEvaluationContext&);
}
