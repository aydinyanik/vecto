#include "node_graph_canvas.hpp"
#include "node_graph_card.hpp"
#include "node_graph_list_rows.hpp"
#include "attribute_tooltips.hpp"
#include <QtWidgets/QApplication>
#include <QtGui/QMouseEvent>
#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
// List item headers fold on click and reorder on drag; the add row opens the item menu.
bool NodeGraphCanvas::listPress(NodeGraphCard& card, const QMouseEvent& event) {
  if (!card.painted || !core::graph_is_list(card.node().kind) || event.button() != Qt::LeftButton) return false;
  const auto* row = card.painted->rowAt(cursor_);
  if (!row) return false;
  if (row->spec.id == kNodeGraphListAdd) {
    if (listAddRequested) listAddRequested(card.node().id, event.globalPosition().toPoint());
    return true;
  }
  const auto item = node_graph_list_header_item(row->spec.id);
  if (!item) return false;
  setFocus(); scene()->setFocusItem(nullptr);
  list_drag_ = ListDrag{card.node().id, *item, event.position(), cursor_};
  return true;
}
bool NodeGraphCanvas::listRelease(const QMouseEvent& event) {
  if (!list_drag_) return false;
  const auto drag = *list_drag_; list_drag_.reset();
  auto* card = nodeCard(drag.node);
  if (!card || !card->painted) return true;
  if ((event.position() - drag.press).manhattanLength() < QApplication::startDragDistance()) {
    card->painted->toggleGroup(drag.scene); return true;
  }
  const auto* row = cardAt(cursor_) == card ? card->painted->rowAt(cursor_) : nullptr;
  if (!row) return true;
  const auto items = core::graph_list_items(card->node());
  std::size_t index = items.size();
  if (const auto target = node_graph_list_header_item(row->spec.id)) {
    const auto at = std::ranges::find(items, *target, &core::GraphListItem::id);
    if (at == items.end()) return true;
    index = std::size_t(at - items.begin());
  } else if (row->spec.id != kNodeGraphListAdd) return true;
  if (index >= items.size()) index = items.empty() ? 0 : items.size() - 1;
  if (listItemMoved) listItemMoved(drag.node, drag.item, index);
  return true;
}
bool NodeGraphCanvas::listItemMenu(NodeGraphCard& card, QPointF at, QPoint global) {
  if (!card.painted || !core::graph_is_list(card.node().kind)) return false;
  const auto* row = card.painted->rowAt(at);
  const auto item = row ? node_graph_list_header_item(row->spec.id) : std::nullopt;
  if (!item) return false;
  cancelGesture();
  if (!isSelected(card.node().id)) { selected_ = {card.node().id}; selectionUpdated(); }
  if (listItemMenuRequested) listItemMenuRequested(card.node().id, *item, global);
  return true;
}
QString NodeGraphCanvas::listRowHelp(QPointF at) const {
  const auto* card = cardAt(at);
  if (!card || !card->painted || !core::graph_is_list(card->node().kind)) return {};
  const auto* row = card->painted->rowAt(at);
  if (!row) return {};
  const bool fields = card->node().kind == core::PropertyGraphNodeKind::field_list;
  if (row->spec.id == kNodeGraphListAdd) return attribute_tooltip(fields ? "nodeGraph.fieldList.add" : "nodeGraph.effectorList.add");
  if (node_graph_list_header_item(row->spec.id)) return attribute_tooltip(fields ? "nodeGraph.fieldList.item" : "nodeGraph.effectorList.item");
  if (row->spec.id.starts_with(kNodeGraphNoiseLinkedPrefix)) return attribute_tooltip("nodeGraph.effectorList.field");
  return {};
}
}  // namespace vecto::ui::windows
