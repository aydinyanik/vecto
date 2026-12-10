// Field drags onto FX cards (docs/features/procedural-materials.md, MAT-012). A Field node
// dragged over a card with Field sockets, a Field wire or a Field from the Object Manager
// shows that card's Fields tab while it is over it; a drop on a socket wires the Field, and
// a drop elsewhere on the card offers the card's Field sockets.
#include "node_graph_canvas.hpp"

#include <QtCore/QLineF>

namespace vecto::ui::windows {

NodeGraphCard* NodeGraphCanvas::fieldCardAt(QPointF at, const core::Uuid& exclude) const {
  // The frontmost card under the point other than `exclude` (a dragged card covers the
  // one it is dragged over).
  for (auto* item : scene()->items(at))
    for (auto& [id, card] : cards_) {
      if (card.item() != item->topLevelItem() || !card.sceneBodyRect().contains(at)) continue;
      if (card.node().id == exclude) break;
      return card.painted && card.painted->hasFieldsTab() ? &card : nullptr;
    }
  return nullptr;
}

std::optional<std::size_t> NodeGraphCanvas::fieldSocketAt(const NodeGraphCard& card, QPointF at) const {
  std::optional<std::size_t> closest;
  double radius = 22;
  for (const auto port : card.painted ? card.painted->fieldPorts() : std::vector<std::size_t>{}) {
    if (const auto rect = card.inputFieldRect(port); rect && rect->contains(at)) return port;
    if (const auto point = card.inputPosition(port)) {
      const double distance = QLineF(at, *point).length() * transform().m11();
      if (distance <= radius) { radius = distance; closest = port; }
    }
  }
  return closest;
}

void NodeGraphCanvas::springFieldCard(const NodeGraphCard* card) {
  const auto id = card ? card->node().id : core::Uuid{};
  if (id == field_card_) return;
  if (auto* previous = field_card_.empty() ? nullptr : nodeCard(field_card_); previous && previous->painted)
    previous->painted->springFields(false);
  field_card_ = id;
  if (card && card->painted) card->painted->springFields(true);
  repaintCanvas();
}

std::optional<GraphOutput> NodeGraphCanvas::fieldOutput(const core::Uuid& node) const {
  const auto* card = nodeCard(node);
  if (!card) return {};
  for (const auto& socket : card->outputSockets())
    if (card->outputType(socket) == QStringLiteral("Field")) return GraphOutput{node, socket};
  return {};
}

std::optional<GraphOutput> NodeGraphCanvas::draggedField() const {
  if (!moved_ || copy_drag_ || extract_drag_ || selected_.size() != 1) return {};
  return fieldOutput(selected_.front());
}

core::Point NodeGraphCanvas::fieldSourcePlacement(const core::Uuid& source, const core::Uuid& node,
                                                  std::optional<std::size_t> port) const {
  const auto* from = core::graph_node(graph_, source);
  const auto* card = nodeCard(source);
  const auto* target = nodeCard(node);
  if (!from || !card || !target) return from ? from->position : core::Point{};
  const auto output = fieldOutput(source);
  const auto exit = output ? card->outputPosition(output->socket) : std::nullopt;
  const auto entry = port ? target->inputPosition(*port) : std::nullopt;
  // The source's right edge sits a wire's length left of the card, its output level with the socket.
  const double dx = target->sceneBodyRect().left() - 60 - card->sceneBodyRect().right();
  const double dy = exit && entry ? entry->y() - exit->y() : target->sceneBodyRect().top() - card->sceneBodyRect().top();
  return {from->position.x + dx, from->position.y + dy};
}

bool NodeGraphCanvas::dropDraggedField(const GraphOutput& source, bool move, QPoint global) {
  auto* card = field_card_.empty() ? nullptr : nodeCard(field_card_);
  if (!card || !card->painted) return false;
  const auto node = card->node().id;
  const auto port = fieldSocketAt(*card, cursor_);
  // The card stays on its Fields tab, so the new wire shows where it lands.
  card->painted->setTab(NodeGraphCardTab::fields);
  springFieldCard(nullptr);
  if (move) {
    graph_.nodes = start_nodes_;
    selected_ = start_selection_;
    syncCards();
  }
  if (!port) {
    if (fieldSocketRequested) fieldSocketRequested(source, node, move, global);
    repaintCanvas();
    return true;
  }
  const std::vector<GraphConnectionEdit> edits{{{node, *port}, source}};
  if (move && nodesDropped) {
    auto nodes = graph_.nodes;
    const auto placed = fieldSourcePlacement(source.node, node, port);
    for (auto& candidate : nodes) if (candidate.id == source.node) candidate.position = placed;
    nodesDropped(nodes, edits);
  } else if (connectionsChanged) {
    connectionsChanged(edits);
  }
  repaintCanvas();
  return true;
}

}  // namespace vecto::ui::windows
