#pragma once

#include "vecto/core/node_graph.hpp"

namespace vecto::core::graph_engine {
struct GraphPass;
struct Context;
[[nodiscard]] std::optional<GraphValue> evaluate_pose_read(
    GraphPass&, const Context&, const Uuid& target, std::string_view socket);
} // namespace vecto::core::graph_engine
