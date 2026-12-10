#include "node_graph_panel.hpp"
#include "node_graph_canvas.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/node_graph_lists.hpp"

#include <QMenu>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
namespace {
QString list_help(core::PropertyGraphNodeKind kind, const char* action) {
  return attribute_tooltip(QString(kind == core::PropertyGraphNodeKind::field_list ? "nodeGraph.fieldList." : "nodeGraph.effectorList.") + action);
}
}  // namespace

void NodeGraphPanel::setupLists() {
  const auto node_kind = [this](const core::Uuid& id) -> std::optional<core::PropertyGraphNodeKind> {
    if (!current_) return {};
    const auto* graph = core::node_graph(editor_.session.document(), *current_);
    const auto* node = graph ? core::graph_node_settings(*graph, id) : nullptr;
    if (!node || !core::graph_is_list(node->kind)) return {};
    return node->kind;
  };
  // Each list edit is validated on a copy first so a rejected edit adds no undo step.
  const auto list_edit = [this](const core::Uuid& id, auto change) {
    const auto* graph = current_ ? core::node_graph(editor_.session.document(), *current_) : nullptr;
    const auto* node = graph ? core::graph_node_settings(*graph, id) : nullptr;
    if (!node) return;
    auto probe = *node;
    if (!change(probe)) return;
    edit([&](core::NodeGraphTag& replacement) {
      if (auto* target = core::graph_node_settings(replacement, id)) *target = std::move(probe);
    });
  };
  canvas_->listAddRequested = [this, node_kind, list_edit](const core::Uuid& id, QPoint screen) {
    const auto kind = node_kind(id);
    if (!kind) return;
    QMenu menu(this); menu.setObjectName("nodeGraphListAddMenu"); menu.setToolTipsVisible(true);
    for (const auto& type : core::graph_list_item_types(*kind)) {
      auto* action = menu.addAction(QString::fromStdString(type.label));
      action->setObjectName("nodeGraphListAdd_" + QString::fromStdString(type.id));
      action->setToolTip(list_help(*kind, "add"));
      action->setData(QString::fromStdString(type.id));
    }
    const auto* chosen = menu.exec(screen);
    if (!chosen) return;
    const auto type = chosen->data().toString().toStdString();
    list_edit(id, [&type](core::PropertyGraphNode& node) { return core::add_graph_list_item(node, type, core::make_uuid_v7()); });
  };
  canvas_->listItemMenuRequested = [this, node_kind, list_edit](const core::Uuid& id, const core::Uuid& item, QPoint screen) {
    const auto kind = node_kind(id);
    if (!kind) return;
    const auto* graph = core::node_graph(editor_.session.document(), *current_);
    const auto items = core::graph_list_items(*core::graph_node_settings(*graph, id));
    const auto found = std::ranges::find(items, item, &core::GraphListItem::id);
    if (found == items.end()) return;
    const auto index = static_cast<std::size_t>(found - items.begin());
    QMenu menu(this); menu.setObjectName("nodeGraphListItemMenu"); menu.setToolTipsVisible(true);
    auto* up = menu.addAction("Move Up"); up->setObjectName("nodeGraphListMoveUp"); up->setToolTip(list_help(*kind, "moveUp")); up->setEnabled(index > 0);
    auto* down = menu.addAction("Move Down"); down->setObjectName("nodeGraphListMoveDown"); down->setToolTip(list_help(*kind, "moveDown")); down->setEnabled(index + 1 < items.size());
    menu.addSeparator();
    auto* remove = menu.addAction("Remove"); remove->setObjectName("nodeGraphListRemove"); remove->setToolTip(list_help(*kind, "remove"));
    const auto* chosen = menu.exec(screen);
    if (chosen == up) list_edit(id, [&](core::PropertyGraphNode& node) { return core::move_graph_list_item(node, item, index - 1); });
    else if (chosen == down) list_edit(id, [&](core::PropertyGraphNode& node) { return core::move_graph_list_item(node, item, index + 1); });
    else if (chosen == remove) list_edit(id, [&](core::PropertyGraphNode& node) { return core::remove_graph_list_item(node, item); });
  };
  canvas_->listItemMoved = [list_edit](const core::Uuid& id, const core::Uuid& item, std::size_t index) {
    list_edit(id, [&](core::PropertyGraphNode& node) { return core::move_graph_list_item(node, item, index); });
  };
}

}  // namespace vecto::ui::windows
