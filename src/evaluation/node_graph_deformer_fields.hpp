#pragma once
#include "node_graph_context.hpp"
#include "node_graph_pass.hpp"

namespace vecto::core::graph_engine {
// A Bend, deformer Modifier or Generate node whose Field sockets carry Fields (MAT-012): its
// deformation reads the node's Fields list as a scene deformer reads its own
// (bind_deformer_fields), and a Generate node's as its scene Generate modifier does
// (GenerateFieldSampling), with the graph's evaluated Fields in their document. Without a
// resolved layer it evaluates as the node alone does. Output is graph-owner-local geometry, as
// evaluate_graph_native's.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_deformer_fields(GraphPass&, const Context&,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds,
    const GeometryEvaluationContext& context);
}  // namespace vecto::core::graph_engine
