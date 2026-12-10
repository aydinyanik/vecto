#include "filter_layer_reach_bracket.hpp"
#include "hierarchy_tree.hpp"
#include "ui_theme_colors.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include <QtGui/QPainter>
#include <QtGui/QTabletEvent>
#include <unordered_set>

namespace vecto::ui::windows {
FilterLayerReachBracket::FilterLayerReachBracket(HierarchyTree& tree, const core::EditorServices& editor)
    : QObject(&tree), tree_(tree), editor_(editor) {
  tree.viewport()->installEventFilter(this);
}
bool FilterLayerReachBracket::eventFilter(QObject* watched, QEvent* event) {
  if (watched != tree_.viewport()) return false;
  QModelIndex next;
  if (event->type() == QEvent::MouseMove) {
    const auto& move = *static_cast<QMouseEvent*>(event);
    if (TabletInput::parked_pointer(move)) return false;
    next = tree_.indexAt(move.position().toPoint());
  } else if (event->type() == QEvent::TabletMove) {
    next = tree_.indexAt(static_cast<QTabletEvent*>(event)->position().toPoint());
  } else if (event->type() != QEvent::Leave) return false;
  if (next != hovered_) { hovered_ = next; tree_.viewport()->update(); }
  return false;
}
void FilterLayerReachBracket::paint() const {
  const auto& document = editor_.session.document();
  std::unordered_set<core::Uuid> layers;
  const auto add_layer = [&](const QModelIndex& row) {
    const auto* key = tree_.hierarchyModel().rowKey(row);
    if (!key || key->kind != HierarchyRowKind::object) return;
    const auto* group = document.find_group(key->id);
    if (group && group->filter_layer) layers.insert(key->id);
  };
  add_layer(hovered_);
  for (const auto& row : tree_.selectionModel()->selectedRows()) add_layer(row);
  if (layers.empty()) return;
  const auto visible_row = [&](QModelIndex row) {
    for (auto parent = row.parent(); parent.isValid(); parent = parent.parent())
      if (!tree_.isExpanded(parent) || tree_.isRowHidden(row.row(), row.parent())) row = parent;
    return row;
  };
  const auto& scene = editor_.frame.scene();
  QPainter painter(tree_.viewport());
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(theme_color(QColor("#F0A05B")), 1.5));
  painter.setBrush(Qt::NoBrush);
  const auto branch_end = [](const QModelIndex& row) {
    return hierarchy_control_x(kHierarchyEnableLeft, row.data(kHierarchyDepthRole).toInt()) - hierarchy_px(4);
  };
  for (const auto& owner : layers) {
    const auto anchor = tree_.hierarchyModel().rowIndex(owner);
    if (!anchor.isValid()) continue;
    const auto anchor_row = visible_row(anchor);
    const auto anchor_rect = tree_.visualRect(anchor_row);
    if (anchor_rect.isEmpty()) continue;
    int top = anchor_rect.center().y(), bottom = top;
    int top_end = branch_end(anchor_row), bottom_end = top_end;
    bool affected = false;
    const auto add_row = [&](QModelIndex row) {
      // Include the reached subtree's headings as well as its painted leaves.
      for (; row.isValid() && row != anchor.parent(); row = row.parent()) {
        const auto visible = visible_row(row);
        const auto rect = tree_.visualRect(visible);
        if (rect.isEmpty()) continue;
        const int y = rect.center().y();
        if (y < top) { top = y; top_end = branch_end(visible); }
        if (y > bottom) { bottom = y; bottom_end = branch_end(visible); }
        affected = true;
      }
    };
    for (const auto& scope : scene.paint_scopes) {
      if (!scope.filter_layer || scope.owner != owner) continue;
      for (auto i = scope.begin; i < std::min(scope.end, scene.items.size()); ++i) {
        const auto& item = scene.items[i];
        auto row = tree_.hierarchyModel().rowIndex(item.owner);
        if (!row.isValid()) row = tree_.hierarchyModel().rowIndex(item.source);
        add_row(row);
      }
    }
    if (!affected) continue;
    // Match paintHierarchyLines' parent branch and each terminal row's indentation.
    const int x = hierarchy_control_x(kHierarchyEnableLeft, anchor_row.data(kHierarchyDepthRole).toInt())
        - kHierarchyDepthIndent + hierarchy_px(9);
    painter.drawLine(x, top, x, bottom);
    painter.drawLine(x, top, top_end, top);
    painter.drawLine(x, bottom, bottom_end, bottom);
    painter.drawLine(x, anchor_rect.center().y(), branch_end(anchor_row), anchor_rect.center().y());
  }
}
}  // namespace vecto::ui::windows
