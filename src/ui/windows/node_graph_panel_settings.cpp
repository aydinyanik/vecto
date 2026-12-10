#include "node_graph_panel.hpp"
#include "attribute_tooltips.hpp"
#include "node_graph_native_row.hpp"
#include "node_graph_node_attributes.hpp"
#include "node_graph_painted_card.hpp"
#include "node_graph_port_types.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidgetAction>
#include <algorithm>

namespace vecto::ui::windows {

void NodeGraphPanel::selectGraphNodes() {
  const auto& shown = editor_.session.selected_graph_nodes();
  std::optional<core::GraphNodeSelection> next;
  if (current_ && !fxGraph() && !canvas_->selectedNodes().empty()) {
    const auto* graph = core::node_graph(editor_.session.displayed_document(), *current_);
    const auto& ids = canvas_->selectedNodes();
    const auto* node = graph ? core::graph_node_settings(*graph, ids.front()) : nullptr;
    if (node && graph_node_settings_in_attributes(node->kind)) next = core::GraphNodeSelection{*current_, ids};
  }
  if (next == shown) return;
  // Another graph's nodes stay shown until this graph selects nodes of its own.
  if (!next && (!shown || !current_ || shown->graph != *current_)) return;
  if (const auto result = editor_.session.select_graph_nodes(next); !result.ok)
    failed_(QString::fromStdString(result.message));
}

void NodeGraphPanel::showSettingMenu(const GraphOutput& source, const core::Uuid& id, QPoint screen) {
  if (!current_) return;
  const auto ref = *current_;
  const auto* card = canvas_->nodeCard(id);
  const auto* origin = canvas_->nodeCard(source.node);
  if (!card || !card->painted || !origin) return;
  const auto node = card->node();
  const auto type = core::graph_native_type(node);
  // A Noise card lists the settings its compact card hides (MAT-010b2).
  const auto drivable = type ? std::vector<NodeGraphPaintedCard::DrivableSetting>{} : card->painted->drivableSettings();
  if (!type && drivable.empty()) return;
  const auto wire_type = origin->outputType(source.socket);
  const auto geometry = core::graph_native_input_count(node);
  const auto visible = core::graph_native_visible_properties(node);
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("nodeGraphSettingMenu"));
  menu.setToolTipsVisible(true);
  menu.setStyleSheet(QStringLiteral("QMenu { menu-scrollable: 1; }"));
  auto* search_action = new QWidgetAction(&menu);
  auto* search = new QLineEdit(&menu);
  search->setObjectName(QStringLiteral("nodeGraphSettingSearch"));
  search->setPlaceholderText(QStringLiteral("Drive setting…"));
  search->setAccessibleName(QStringLiteral("Search node settings"));
  search->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphSettingSearch")));
  search_action->setDefaultWidget(search);
  menu.addAction(search_action);
  std::vector<QAction*> choices;
  for (const auto& setting : drivable) {
    if (!graph_port_accepts(card->painted->inputSocketType(setting.port), wire_type)) continue;
    auto* action = menu.addAction(setting.label);
    action->setData(static_cast<qulonglong>(setting.port));
    action->setToolTip(setting.help);
    choices.push_back(action);
  }
  if (type) for (std::size_t index = 0; index < type->properties.size(); ++index) {
    const auto port = geometry + index;
    if (index < visible.size() && !visible[index]) continue;
    if (core::graph_input(node, port) || !graph_port_accepts(card->painted->inputSocketType(port), wire_type)) continue;
    auto* action = menu.addAction(native_input_label(node, port));
    action->setData(static_cast<qulonglong>(port));
    action->setToolTip(native_field_tooltip(type->properties[index]));
    choices.push_back(action);
  }
  if (choices.empty()) {
    failed_(QStringLiteral("This node has no free setting of the wire's type to drive."));
    return;
  }
  connect(search, &QLineEdit::textChanged, &menu, [choices](const QString& text) {
    const auto terms = text.simplified().split(' ', Qt::SkipEmptyParts);
    for (auto* action : choices)
      action->setVisible(std::ranges::all_of(terms, [&](const auto& term) {
        return action->text().contains(term, Qt::CaseInsensitive);
      }));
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
  menu.exec(screen);
  if (!chosen || current_ != ref || !canvas_->connectionsChanged) return;
  finishNumeric();
  const GraphSocket input{id, static_cast<std::size_t>(chosen->data().toULongLong())};
  canvas_->connectionsChanged({{input, source}});
}

}  // namespace vecto::ui::windows
