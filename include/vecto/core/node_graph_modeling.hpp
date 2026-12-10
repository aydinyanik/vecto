#pragma once

#include "vecto/core/node_graph_groups.hpp"

namespace vecto::core {
[[nodiscard]] std::vector<GraphSocketDefinition> graph_modeling_sockets(const PropertyGraphNode&, bool outputs);
void configure_graph_modeling(PropertyGraphNode&);
[[nodiscard]] bool valid_graph_modeling(const PropertyGraphNode&);
[[nodiscard]] std::optional<GraphValue> graph_modeling_input(const PropertyGraphNode&, std::size_t,
    std::optional<GraphValue>, std::string& error);
[[nodiscard]] std::optional<GraphValue> evaluate_graph_modeling(const PropertyGraphNode&,
    const std::vector<GraphValue>&, std::string_view socket, std::string& error);
} // namespace vecto::core
