#pragma once
#include "vecto/core/node_graph_native.hpp"

namespace vecto::ui::windows {
struct NodeGraphCardField {
  core::NativeGraphProperty spec;
  std::optional<std::size_t> port;
};
bool painted_card_kind(core::PropertyGraphNodeKind kind);
std::vector<NodeGraphCardField> node_graph_card_fields(const core::PropertyGraphNode& node);
bool node_graph_card_field_visible(const core::PropertyGraphNode& node,
    const core::NativeGraphProperty& spec, std::optional<std::size_t> port);
inline bool node_graph_card_field_visible(const core::PropertyGraphNode& node, const NodeGraphCardField& field) {
  return node_graph_card_field_visible(node, field.spec, field.port);
}
void update_node_graph_card_field_spec(const core::PropertyGraphNode& node,
    core::NativeGraphProperty& spec, std::optional<std::size_t> port);
std::string node_graph_card_field_label(const core::PropertyGraphNode& node, const core::NativeGraphProperty& spec);
std::string_view node_graph_string_help(core::PropertyGraphNodeKind kind, std::size_t port);
}
