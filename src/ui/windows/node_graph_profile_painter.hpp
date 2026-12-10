#pragma once
#include <QtCore/QRectF>
#include <QtCore/QStringList>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
class QPainter;
class QWidget;
namespace vecto::core {
enum class PropertyGraphNodeKind : std::uint8_t;
struct PropertyGraphNode;
}
namespace vecto::ui::windows {
struct NodeGraphProfileSpec {
  QString object_name, caption_suffix;
  QStringList labels;
  std::vector<std::string> names;
};
const NodeGraphProfileSpec& node_graph_profile_spec(core::PropertyGraphNodeKind kind);
// Which of a node's curves it offers: a Field node only those its Field Type reads.
[[nodiscard]] std::vector<bool> node_graph_profiles_used(const core::PropertyGraphNode& node);
// `tab`, or the first curve the node offers when `tab` is not one of them.
[[nodiscard]] int node_graph_profile_tab(const core::PropertyGraphNode& node, int tab);
void layout_node_graph_profile_page(QWidget& page, QWidget& caption, QWidget& curve);
class NodeGraphProfilePainter {
 public:
  explicit NodeGraphProfilePainter(QWidget& theme);
  ~NodeGraphProfilePainter();
  void refreshTheme();
  int height(core::PropertyGraphNodeKind) const;
  QRectF paintChrome(QPainter&, QRect, core::PropertyGraphNodeKind, int tab, const std::vector<bool>& used);
 private:
  class Tabs;
  Tabs& tabs(core::PropertyGraphNodeKind) const;
  std::unique_ptr<Tabs> trim_, blend_, curve_, field_;
};
}
