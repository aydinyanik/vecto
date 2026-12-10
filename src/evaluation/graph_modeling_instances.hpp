#pragma once
#include "graph_modeling_geometry.hpp"

namespace vecto::core {
[[nodiscard]] GraphGeometryPtr evaluate_graph_instances(const PropertyGraphNode&, const std::vector<GraphValue>&, std::string& error);
} // namespace vecto::core
