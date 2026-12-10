#pragma once
// Fields wired into geometry node settings (docs/features/procedural-materials.md, MAT-012b).
// A Primitive, Bend or deformer Modifier node's Field socket for target `property` is the
// input whose input_properties entry is "field:<property>" (graph_field_socket); the sockets
// follow its settings, so the socket's port is its entry's index. The node's Fields list (PropertyGraphNode::field_layers)
// holds one source layer per wired Field source (field_id = the source node's id), whose
// targets are the settings it is wired into. Its layer channels animate on the object holding
// the graph as graph_node.<node>.field.layer.<layer>.<member>.
#include "vecto/core/document.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/primitive_field_targets.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

inline constexpr std::string_view kGraphNodeFieldPrefix = "graph_node.";

// The address of `node`'s Field layer channel `property` (field.layer.<layer>.<member>).
[[nodiscard]] inline std::string graph_node_field_property(const Uuid& node, std::string_view property) {
  return std::string(kGraphNodeFieldPrefix) + node.text() + '.' + std::string(property);
}

// Whether `node` has Field sockets on its settings: Primitive nodes, Bend nodes, Modifier
// nodes of a deformer that reads no document object, and Generate nodes
// (graph_generate_field_kind) (MAT-012). Cloner nodes take Fields only through their
// Effectors, as a Cloner object does.
[[nodiscard]] bool graph_node_takes_fields(const PropertyGraphNode& node) noexcept;

// The Generate modifier kind of a graph node whose Fields the shared Generate curve sampling
// reads (GenerateFieldSampling): the Path Offset, Trim Curve, Rounding, Resampler, Subdivide,
// Weld, Bridge, Close Gaps and Symmetry nodes, and Modifier nodes of the curve kinds (Extrude,
// Path Outline, SDF Blend, Grid Split and the rest). Empty for any other node.
[[nodiscard]] std::optional<GenerateModifierKind> graph_generate_field_kind(const PropertyGraphNode& node) noexcept;

// The targets `node`'s Field sockets offer, in socket order: those of the same scene object
// set to the node's settings (graph_primitive_field_targets, deformer_field_targets,
// generate_field_targets).
[[nodiscard]] std::vector<PrimitiveFieldTarget> graph_node_field_targets(const PropertyGraphNode& node);

// Whether input_properties[first...] of `node` are distinct Field sockets of its targets.
[[nodiscard]] bool graph_node_field_sockets_valid(const PropertyGraphNode& node, std::size_t first);

// Where an object graph holds node `node`: the object, its graph and the node's position.
struct GraphFieldNodePlace final {
  Uuid object;
  std::size_t graph{}, node{};
};
// Only nodes that take Fields are found; empty for anything else.
[[nodiscard]] std::optional<GraphFieldNodePlace> graph_field_node_place(const Document&, const Uuid& node);
[[nodiscard]] std::optional<Uuid> graph_field_node_object(const Document&, const Uuid& node);
[[nodiscard]] const PropertyGraphNode* graph_field_node(const Document&, const Uuid& node);
[[nodiscard]] const NodeGraphTag* graph_field_node_graph(const Document&, const Uuid& node);

// The node's Fields list, for the shared Field layer controls (field_layers_in).
[[nodiscard]] const std::vector<FieldAssignment>* graph_node_field_layers(const Document&, const Uuid& node);
[[nodiscard]] std::vector<FieldAssignment>* mutable_graph_node_field_layers(Document&, const Uuid& node);

// Whether `layers` may be `node`'s Fields list: a node that takes no Fields has none, and
// every source layer names a node wired into one of its Field sockets.
[[nodiscard]] bool graph_node_field_layers_valid(const PropertyGraphNode& node, const std::vector<FieldAssignment>& layers);

// Gives each node that takes Fields the source layers of its wired Field sockets, as
// sync_graph_field_layers does for FX nodes (which runs this): a wired source without a layer
// gets one with the defaults of a new Field layer (read Per Point on a Primitive node), a layer's targets become the
// sockets its source is wired into, and a source layer whose source is no longer wired is
// removed. Unwired Field sockets are removed with their ports; nodes that take no Fields lose
// any layers.
void sync_graph_node_field_layers(NodeGraphTag& graph);

// The port of `node`'s input_properties[0]: after the image inputs of an FX node, 0 for a
// geometry node (graph_fx_field_socket and graph_fx_field_port serve both).
[[nodiscard]] std::size_t graph_field_socket_offset(const PropertyGraphNode& node) noexcept;

}  // namespace vecto::core
