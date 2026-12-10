#pragma once
#include "vecto/core/geometry_evaluation_context.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/document_algorithms.hpp"

namespace vecto::core {
// Graph geometry fed to a native deformer in place of its document references,
// in graph-owner-local space. Null sockets are unconnected.
struct GraphDeformerInputs {
  GraphGeometryPtr guide, rail, fit, cutters;
};
[[nodiscard]] bool graph_deformer_reads_inputs(DeformerKind) noexcept;
class GraphDeformerFields;
// Spline, Fit to Curve and Slice Extend through the native algorithm, prepared
// like the hierarchy prepares them from referenced objects; with the node's wired
// Fields when `fields` is set (node_graph_bend.hpp).
[[nodiscard]] std::optional<GraphValue> evaluate_graph_referenced_deformer(const Document&, const BendIntent&,
    const GraphGeometryPtr& input, const GraphDeformerInputs&, const GeometryEvaluationContext&, std::string& error,
    GraphDeformerFields* fields = nullptr);
}
