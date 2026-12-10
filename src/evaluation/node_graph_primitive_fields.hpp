#pragma once
#include "node_graph_context.hpp"
#include "node_graph_pass.hpp"

namespace vecto::core {
struct GraphPrimitiveFields;
}

namespace vecto::core::graph_engine {
// The geometry of a Primitive node's private document (configured_graph_primitive), with its
// wired Fields when `fields` is set.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_primitive_document(const Document& document,
    std::shared_ptr<const GraphPrimitiveFields> fields, std::string& error);
// Whether Primitive, Bend or deformer Modifier node `node` has a Field wired into one of its
// Field sockets (MAT-012b); `inputs` are its evaluated inputs.
[[nodiscard]] bool graph_node_fielded(const PropertyGraphNode& node, const std::vector<GraphValue>& inputs) noexcept;
// A Primitive node whose Field sockets carry Fields: its settings vary per element as the same
// layers vary a scene primitive's (sample_primitive_fields), read from the graph's evaluated
// Fields in their document. Output is graph-owner-local geometry, as evaluate_graph_primitive's.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_primitive_fields(GraphPass&, const Context&,
    const std::vector<GraphValue>& inputs, std::string& error);
}
