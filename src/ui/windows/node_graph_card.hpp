#pragma once
#include "node_graph_node.hpp"
#include "node_graph_painted_card.hpp"

namespace vecto::ui::windows {
// Scene geometry is shared by painted modeling cards and retained proxy families.
// A handle never manufactures a QWidget for a painted card.
struct NodeGraphCard {
  NodeGraphNode* widget{};
  NodeGraphPaintedCard* painted{};
  QGraphicsItem* item() const;
  const core::PropertyGraphNode& node() const;
  QRectF sceneBodyRect() const;
  bool fieldAt(QPointF local) const;
  std::optional<QRectF> inputFieldRect(std::size_t port) const;
  std::optional<QPointF> inputPosition(std::size_t port) const;
  // Where a wire into `port` ends (a painted card's hidden tab socket ends at its tab icon).
  std::optional<QPointF> wirePosition(std::size_t port) const;
  std::size_t inputPortCount() const;
  std::optional<QPointF> outputPosition(std::string_view socket = {}) const;
  std::vector<std::string> outputSockets() const;
  QString outputType(std::string_view socket = {}) const;
  QString inputType(std::size_t port) const;
  QString inputSocketType(std::size_t port) const;
  QString inputSocketHelp(std::size_t port) const;
  QString outputSocketHelp(std::string_view socket) const;
  bool acceptsConnection(std::size_t port, const NodeGraphCard& source, std::string_view socket = {}) const;
  void hoverConnection(std::optional<QPointF> point);
  void previewInput(std::optional<std::size_t> port);
  bool setConnectedInputTypes(std::vector<QString> types);
  void setConnectedOutputs(std::set<std::string> outputs);
  void setInspection(std::optional<core::GraphValue> value, std::string_view socket = {});
  void refresh(const core::PropertyGraphNode&, bool selected, double frame, double fps, QString diagnostic);
};
}
