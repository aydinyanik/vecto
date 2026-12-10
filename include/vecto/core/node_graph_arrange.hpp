#pragma once
#include "vecto/core/node_graph.hpp"
#include <functional>
#include <span>

namespace vecto::core {
// A node card's body size in editor space, supplied by the caller (the graph
// editor measures its cards; scripts use the card estimate).
struct GraphNodeExtent final {
  double width{}, height{};
};
using GraphNodeExtentOf = std::function<GraphNodeExtent(const PropertyGraphNode&)>;

struct GraphArrangeOptions final {
  // The editor grid cell: one cell between columns, half a cell between rows.
  double spacing{55};
  // Places every arranged card's top-left corner on the grid.
  bool snap{true};
};

// Auto Arrange: lays out `nodes` (every node when empty) left to right by data
// flow. Each node sits in a column left of every node it feeds, so wires run
// left to right; nodes in a column line up with their consumers, in input-port
// order. Separate connected parts stack top to bottom in their original order.
// The arranged nodes keep their original top-left corner; other nodes stay.
// Changes only node positions and returns whether any moved.
bool arrange_graph_nodes(NodeGraphTag& graph, std::span<const Uuid> nodes, const GraphNodeExtentOf& extent,
                         GraphArrangeOptions options = {});
}  // namespace vecto::core
