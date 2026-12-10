#pragma once
#include "vecto/core/match_const.hpp"
#include "vecto/core/node_graph_native.hpp"
#include <unordered_map>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
[[nodiscard]] constexpr bool graph_is_loop(PropertyGraphNodeKind kind) {
  return kind == PropertyGraphNodeKind::loop_begin || kind == PropertyGraphNodeKind::loop_end;
}
[[nodiscard]] constexpr bool graph_has_loop_controls(PropertyGraphNodeKind kind) {
  return graph_is_loop(kind) || kind == PropertyGraphNodeKind::set_point_position || kind == PropertyGraphNodeKind::geometry_property;
}
[[nodiscard]] constexpr bool graph_has_socket_controls(PropertyGraphNodeKind kind) {
  return graph_has_loop_controls(kind) || graph_is_modeling(kind);
}
[[nodiscard]] constexpr bool graph_is_group(PropertyGraphNodeKind kind) {
  return kind == PropertyGraphNodeKind::group || kind == PropertyGraphNodeKind::group_input || kind == PropertyGraphNodeKind::group_output;
}
[[nodiscard]] constexpr bool graph_named_outputs(PropertyGraphNodeKind kind) {
  return graph_is_modeling(kind) || graph_is_loop(kind) || kind == PropertyGraphNodeKind::geometry_property || graph_has_target(kind) || kind == PropertyGraphNodeKind::group || kind == PropertyGraphNodeKind::group_input ||
      kind == PropertyGraphNodeKind::fx_input || kind == PropertyGraphNodeKind::fx_repeat_begin || graph_shader_named_outputs(kind);
}
[[nodiscard]] std::span<const NodeGraphTag> graph_scopes(const Document&, const Uuid& owner);
[[nodiscard]] std::span<NodeGraphTag> mutable_graph_scopes(Document&, const Uuid& owner);
template <class D> [[nodiscard]] std::span<match_const_t<D, NodeGraphTag>> graph_scopes_in(D& doc, const Uuid& owner) {
  if constexpr (std::is_const_v<D>) return graph_scopes(doc, owner);
  else return mutable_graph_scopes(doc, owner);
}
[[nodiscard]] NodeGraphRef graph_authored_ref(const Document&, const NodeGraphRef&);
[[nodiscard]] std::vector<Uuid> graph_group_owners(const Document&, const Uuid& definition);
[[nodiscard]] bool valid_graph_groups(const Document&);
void configure_graph_group(const Document&, PropertyGraphNode&);
void configure_graph_socket_node(PropertyGraphNode&, std::span<const GraphSocketDefinition>);
[[nodiscard]] std::string_view graph_socket_type_name(GraphSocketType);
[[nodiscard]] GraphSocketDefinition make_graph_socket(GraphSocketType, std::string name);
[[nodiscard]] bool valid_graph_socket(const GraphSocketDefinition&);
[[nodiscard]] GraphValue graph_socket_value(const GraphSocketDefinition&, const GraphSocketValue* = nullptr);
[[nodiscard]] NativeGraphNodeType graph_group_controls(const Document&, const PropertyGraphNode&);
[[nodiscard]] std::vector<GraphSocketDefinition> graph_group_sockets(const Document&, const PropertyGraphNode&, bool outputs);
// Socket parameters: socket.<id> holds a scalar socket's value or a vector's x;
// socket.<id>.x|y|z address vector components.
enum class GraphSocketAxis : std::uint8_t { none, x, y, z };
[[nodiscard]] std::optional<AnimationValue> graph_socket_value(const PropertyGraphNode&, const Uuid& socket, GraphSocketAxis);
[[nodiscard]] bool valid_graph_socket_value(const Document&, const PropertyGraphNode&, const Uuid& socket, GraphSocketAxis, const AnimationValue&);
// The same check against explicit sockets (an FX Graph's controls, which its Input node holds).
[[nodiscard]] bool valid_graph_socket_value(std::span<const GraphSocketDefinition>, const Uuid& socket, GraphSocketAxis, const AnimationValue&);
bool apply_graph_socket_value(PropertyGraphNode&, const Uuid& socket, GraphSocketAxis, const AnimationValue&);
struct ExpandedNodeGraph final {
  NodeGraphTag graph;
  std::unordered_map<std::string, GraphNodeRef> origins;
  std::vector<GraphDiagnostic> diagnostics;
  std::vector<Uuid> definitions;  // Node Group definitions the expansion looked up (found or missing)
};
[[nodiscard]] ExpandedNodeGraph expand_node_graph(const Document&, const NodeGraphRef&, const NodeGraphTag&);
[[nodiscard]] Uuid expanded_graph_node(const GraphNodeRef&);
} // namespace vecto::core
