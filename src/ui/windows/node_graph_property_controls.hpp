#pragma once
#include "collapsible_attribute_section.hpp"
#include "vecto/core/node_graph.hpp"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <map>
#include <set>

namespace vecto::ui::windows {
struct NodeGraphPropertyView {
  std::map<std::string, bool> expanded;
  std::set<std::string> temporary;
  friend bool operator==(const NodeGraphPropertyView&, const NodeGraphPropertyView&) = default;
};
// Property sockets share the inspector's groups. Folding is presentation state;
// connected sockets remain reachable, with their stable property IDs unchanged.
class NodeGraphPropertyControls final : public QWidget {
 public:
  explicit NodeGraphPropertyControls(QWidget* parent, bool card_interior = false);
   static QString styleRules();
  std::function<void()> geometryChanged;
  void refresh(std::vector<core::GraphWriteProperty> specs, const core::PropertyGraphNode& node,
               const std::set<std::string>& connected_outputs);
  std::optional<QRectF> socketRect(std::string_view id) const;
  void setInspection(std::string_view id, const std::optional<core::GraphValue>& value);
  void hoverConnection(std::optional<QPointF> point);
  NodeGraphPropertyView viewState() const;
  void restoreView(const NodeGraphPropertyView&);
  void paintControl(QPainter&);
 protected:
  bool event(QEvent* event) override;
 private:
  void createGroup(const std::string& name, const std::map<std::string, bool>& expanded);
  QRectF bounds(const QWidget& group) const;
  void updateLinks();
  void relayout();
  struct Row { QLabel* normal; QLabel* linked; bool connected; };
  struct Group { CollapsibleAttributeSection* section; QWidget* links; QVBoxLayout* rows; QVBoxLayout* linked_rows; };
  std::vector<core::GraphWriteProperty> specs_;
  std::map<std::string, Row> rows_;
  std::map<std::string, Group> groups_;
  std::vector<QPointer<CollapsibleAttributeSection>> temporary_;
  bool pending_{};
};
}
