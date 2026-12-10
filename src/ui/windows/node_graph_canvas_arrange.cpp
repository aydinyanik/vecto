// Auto Arrange in the Node Graph editor: the toolbar's Arrange button and its key (L)
// lay the nodes out by data flow (vecto/core/node_graph_arrange.hpp) using the cards'
// measured sizes, and commit the new positions like a node drag.
#include "node_graph_canvas.hpp"

#include "node_graph_preferences.hpp"
#include "vecto/core/node_graph_arrange.hpp"

namespace vecto::ui::windows {

void NodeGraphCanvas::arrangeNodes() {
  // Two or more selected nodes arrange as a group; otherwise every node at this level does.
  const bool selected_only = selected_.size() > 1;
  auto arranged = graph_;
  const auto extent = [this](const core::PropertyGraphNode& node) {
    const auto body = bodyRect(node);
    return core::GraphNodeExtent{body.width(), body.height()};
  };
  const core::GraphArrangeOptions options{gridSpacing, node_graph_preferences().snap_to_grid()};
  // An empty span arranges every node at this level.
  std::span<const core::Uuid> nodes;
  if (selected_only) nodes = selected_;
  if (!core::arrange_graph_nodes(arranged, nodes, extent, options) || !nodesDropped) return;
  nodesDropped(arranged.nodes, {});
}

}  // namespace vecto::ui::windows
