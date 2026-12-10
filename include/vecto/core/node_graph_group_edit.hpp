#pragma once
#include "vecto/core/node_graph_groups.hpp"

namespace vecto::core {
// Structural transactions operate on a candidate Document. Callers publish only on success.
[[nodiscard]] bool group_graph_nodes(Document&, const NodeGraphRef&, std::span<const Uuid>, std::string name, Uuid& placement);
[[nodiscard]] bool ungroup_graph_nodes(Document&, const NodeGraphRef&, std::span<const Uuid>, std::vector<Uuid>& selected);
[[nodiscard]] bool make_graph_group_unique(Document&, const NodeGraphRef&, const Uuid&);
[[nodiscard]] bool expose_graph_input(Document&, const NodeGraphRef&, const Uuid&, std::size_t);
[[nodiscard]] bool expose_graph_output(Document&, const NodeGraphRef&, const Uuid&, std::string_view socket);
[[nodiscard]] GraphSocketDefinition graph_input_socket(const Document&, const Uuid&, const PropertyGraphNode&, std::size_t);
[[nodiscard]] GraphSocketDefinition graph_output_socket(const Document&, const Uuid&, const PropertyGraphNode&, std::string_view, const NodeGraphTag* scope = nullptr);
} // namespace vecto::core
