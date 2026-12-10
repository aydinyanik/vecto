#pragma once

namespace vecto::ui::windows {
class NodeGraphPanel;
// Refreshes authored fields and evaluated socket inspection for the current graph.
class NodeGraphPanelFields final {
 public:
  static void refresh(NodeGraphPanel& panel);
};
}
