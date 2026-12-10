#pragma once
#include "node_graph_native_controls.hpp"
#include "vecto/core/node_graph_groups.hpp"

namespace vecto::ui::windows {
// Group interfaces reuse the same retained, animated property fields as native nodes.
class NodeGraphGroupControls final : public QWidget {
 public:
  NodeGraphGroupControls(core::EditorServices& editor, const core::PropertyGraphNode& node,
      NodeGraphNativeControls::Addresses addresses, std::function<void()> changed,
      std::function<void(QString)> failed, QWidget* parent, bool controls_only = false);
  void refresh();
  // Shows `unit` and scrubs in `step` on the numeric fields of the input socket named `name`, for a
  // caller that knows the units (a track link's pixel Offset).
  void setInputUnit(std::string_view name, const QString& unit, double step);
  std::function<void(int)> propertyChanged;
  std::optional<QRectF> inputRect(std::size_t port) const;
  std::optional<QRectF> outputRect(std::string_view socket) const;
 private:
  std::vector<QWidget*> inputs_;
  std::vector<std::pair<std::string, QWidget*>> outputs_;
  std::vector<NodeGraphNativeControls*> controls_;
  std::vector<std::pair<std::string, NodeGraphNativeControls*>> named_;
};
}
