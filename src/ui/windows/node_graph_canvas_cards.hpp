#pragma once
#include "node_graph_native_row.hpp"
#include <QtCore/QJsonObject>

namespace vecto::ui::windows {
class NodeGraphCanvas;
// Reconciles scene-owned card presentations without owning document state.
class NodeGraphCanvasCards final {
 public:
  static void sync(NodeGraphCanvas& canvas);
  static void invalidatePanEdges(NodeGraphCanvas& canvas, int dx, int dy);
  static void configure(NodeGraphCanvas& canvas, core::EditorServices& editor,
      std::function<NodeGraphNativeRow::Addresses(const core::Uuid&)> addresses,
      std::function<void()> changed, std::function<void(QString)> failed);
  static QWidget* activate(NodeGraphCanvas& canvas, const core::Uuid& node, std::string_view property, bool focus);
  static bool tab(NodeGraphCanvas& canvas, bool backwards);
  // Moves the live card editor onto its row, or hides it while the row is folded away.
  // Returns whether the editor is shown.
  static bool placeEditor(NodeGraphCanvas& canvas);
  static QJsonObject diagnostics(const NodeGraphCanvas& canvas);
};
}
