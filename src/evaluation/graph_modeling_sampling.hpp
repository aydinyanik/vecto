#pragma once
#include "graph_modeling_geometry.hpp"

namespace vecto::core {
struct GraphCurveMetrics;
[[nodiscard]] std::optional<GraphValue> evaluate_graph_sampling(const PropertyGraphNode&, const std::vector<GraphValue>&,
    std::string_view socket, std::string& error);
} // namespace vecto::core
