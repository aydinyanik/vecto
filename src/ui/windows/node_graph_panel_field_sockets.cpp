// Field sockets of FX and Primitive nodes in object graphs (docs/features/procedural-materials.md,
// MAT-012): a Field dropped on a card off its sockets picks one from a list, and an Object Manager
// Field becomes an Object Properties node wired into the socket.
#include "node_graph_panel.hpp"

#include "attribute_tooltips.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidgetAction>

#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

std::string NodeGraphPanel::chooseFieldSocket(const core::Uuid& id, QPoint screen) {
  if (!current_) return {};
  const auto* graph = core::node_graph(editor_.session.document(), *current_);
  const auto* node = graph ? core::graph_node(*graph, id) : nullptr;
  const auto sockets = node ? core::graph_fx_field_sockets(*graph, *node) : std::vector<core::GraphFxFieldSocket>{};
  if (sockets.empty()) return {};
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("nodeGraphFieldSocketMenu"));
  menu.setToolTipsVisible(true);
  menu.setStyleSheet(QStringLiteral("QMenu { menu-scrollable: 1; }"));
  auto* search_action = new QWidgetAction(&menu);
  auto* search = new QLineEdit(&menu);
  search->setObjectName(QStringLiteral("nodeGraphFieldSocketSearch"));
  search->setPlaceholderText(QStringLiteral("Drive with the Field…"));
  search->setAccessibleName(QStringLiteral("Search Field sockets"));
  search->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphFieldSocketSearch")));
  search_action->setDefaultWidget(search);
  menu.addAction(search_action);
  std::vector<QAction*> choices;
  for (const auto& socket : sockets) {
    auto* action = menu.addAction(QString::fromStdString(socket.label));
    action->setData(QString::fromStdString(socket.field));
    // A geometry node's sockets are its Field targets, help-keyed by their property ids (MAT-012).
    const auto help = core::graph_node_takes_fields(*node) ? QString::fromStdString(socket.field)
        : QStringLiteral("effect.item.") + QString::fromStdString(socket.field);
    action->setToolTip(attribute_action_tooltip(help));
    choices.push_back(action);
  }
  connect(search, &QLineEdit::textChanged, &menu, [choices](const QString& text) {
    const auto terms = text.simplified().split(' ', Qt::SkipEmptyParts);
    for (auto* action : choices)
      action->setVisible(std::ranges::all_of(terms, [&](const auto& term) { return action->text().contains(term, Qt::CaseInsensitive); }));
  });
  connect(search, &QLineEdit::returnPressed, &menu, [&menu, choices] {
    for (auto* action : choices)
      if (action->isVisible()) {
        menu.setActiveAction(action);
        action->trigger();
        menu.close();
        return;
      }
  });
  search->setFocus();
  QAction* chosen{};
  for (auto* action : choices) connect(action, &QAction::triggered, &menu, [&chosen, action] { chosen = action; });
  const auto ref = *current_;
  menu.exec(screen);
  if (!chosen || current_ != ref) return {};
  return chosen->data().toString().toStdString();
}

void NodeGraphPanel::offerFieldSockets(const GraphOutput& source, const core::Uuid& node, bool move, QPoint screen) {
  const auto field = chooseFieldSocket(node, screen);
  if (field.empty()) return;
  // Where the socket will be: an existing one's port, or the port a new one takes.
  std::optional<std::size_t> port;
  if (const auto* graph = core::node_graph(editor_.session.document(), *current_))
    if (const auto* target = core::graph_node(*graph, node)) {
      const auto sockets = core::graph_fx_field_sockets(*graph, *target);
      if (const auto found = std::ranges::find(sockets, field, &core::GraphFxFieldSocket::field); found != sockets.end())
        port = found->port;
    }
  const auto placed = canvas_->fieldSourcePlacement(source.node, node, port);
  std::string refusal;
  edit([&](core::NodeGraphTag& graph) {
    if (move)
      if (auto from = std::ranges::find(graph.nodes, source.node, &core::PropertyGraphNode::id); from != graph.nodes.end())
        from->position = placed;
    refusal = core::connect_graph_fx_field(graph, node, field, source.node, source.socket);
  });
  if (!refusal.empty()) failed_(QString::fromStdString(refusal));
}

void NodeGraphPanel::dropFieldObject(const core::Uuid& field, const core::Uuid& node, std::optional<std::size_t> port,
                                     QPoint screen) {
  if (!current_) return;
  const auto* graph = core::node_graph(editor_.session.document(), *current_);
  const auto* target = graph ? core::graph_node(*graph, node) : nullptr;
  if (!target) return;
  std::string parameter;
  if (port) {
    const auto sockets = core::graph_fx_field_sockets(*graph, *target);
    if (const auto found = std::ranges::find(sockets, *port, &core::GraphFxFieldSocket::port); found != sockets.end())
      parameter = found->field;
  }
  if (parameter.empty()) parameter = chooseFieldSocket(node, screen);
  if (parameter.empty()) return;
  core::PropertyGraphNode reader;
  reader.id = core::make_uuid_v7();
  reader.kind = core::PropertyGraphNodeKind::read_animated;
  reader.reference.absolute = true;
  reader.reference.target = field;
  if (const auto* object = editor_.session.document().object_of(field)) reader.name = object->name + " Properties";
  // Left of the card, level with its Field socket.
  const auto* card = canvas_->nodeCard(node);
  const auto body = card ? card->sceneBodyRect() : QRectF(target->position.x, target->position.y, 220, 80);
  const auto socket = card && port ? card->inputPosition(*port) : std::nullopt;
  reader.position = {body.left() - 60 - 346, (socket ? socket->y() : body.top() + 60) - 60};
  std::string refusal;
  edit([&](core::NodeGraphTag& edited) {
    edited.nodes.push_back(reader);
    refusal = core::connect_graph_fx_field(edited, node, parameter, reader.id, core::kGraphField);
  });
  if (!refusal.empty()) failed_(QString::fromStdString(refusal));
  else canvas_->selectNode(reader.id);
}

}  // namespace vecto::ui::windows
