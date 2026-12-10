#include "hierarchy_drop_geometry.hpp"
#include "ui_theme_colors.hpp"

namespace vecto::ui::windows {

QModelIndex hierarchy_last_visible_descendant(const QTreeView& tree, QModelIndex row) {
  const auto* model = tree.model();
  while (row.isValid() && tree.isExpanded(row)) {
    QModelIndex last;
    for (int i = model->rowCount(row) - 1; i >= 0; --i)
      if (!tree.isRowHidden(i, row)) { last = model->index(i, 0, row); break; }
    if (!last.isValid()) break;
    row = last;
  }
  return row;
}

void paint_hierarchy_drop(QTreeView& tree, const HierarchyDropLocation& preview) {
  QPainter painter(tree.viewport());
  painter.setRenderHint(QPainter::Antialiasing);
  painter.translate(0.5, 0.5);
  painter.setPen(QPen(QColor("#F0A05B"), 1.5)); painter.setBrush(Qt::NoBrush);
  const auto trunk_x = [](int depth) { return hierarchy_control_x(kHierarchyEnableLeft, depth) + hierarchy_px(9); };
  const QModelIndex parent = preview.parent;
  for (auto child = parent; child.isValid() && child.parent().isValid(); child = child.parent()) {
    const auto ancestor = child.parent();
    const auto from = tree.visualRect(ancestor), to = tree.visualRect(child);
    const int depth = ancestor.data(kHierarchyDepthRole).toInt(), x = trunk_x(depth);
    painter.drawLine(x, from.center().y() + hierarchy_px(11), x, to.center().y());
    painter.drawLine(x, to.center().y(), hierarchy_control_x(kHierarchyEnableLeft, depth + 1) - hierarchy_px(4), to.center().y());
  }
  QRect row = preview.anchor.isValid() ? tree.visualRect(preview.anchor) : QRect(0, 0, tree.viewport()->width(), 1);
  const int right = tree.viewport()->width() - hierarchy_px(4);
  if (preview.position == HierarchyDropPosition::inside && preview.anchor.isValid()) {
    const int depth = preview.anchor.data(kHierarchyDepthRole).toInt();
    const int left = hierarchy_control_x(kHierarchyEnableLeft, depth) - hierarchy_px(4);
    const qreal radius = ui_corner_radius(hierarchy_px(5), &tree);
    painter.drawRoundedRect(QRectF(left, row.top() + 1, std::max(0, right - left), row.height() - 2), radius, radius);
    if (parent.isValid()) painter.drawLine(trunk_x(depth), row.center().y() + hierarchy_px(11), trunk_x(depth), row.bottom() + 1);
    return;
  }
  if (preview.anchor.isValid() && preview.position == HierarchyDropPosition::below)
    row = tree.visualRect(hierarchy_last_visible_descendant(tree, preview.anchor));
  const int y = preview.position == HierarchyDropPosition::above ? row.top() : row.bottom() + 1;
  const int left = hierarchy_control_x(kHierarchyEnableLeft, preview.depth) - hierarchy_px(4);
  if (parent.isValid()) {
    const int x = trunk_x(preview.depth - 1);
    painter.drawLine(x, tree.visualRect(parent).center().y() + hierarchy_px(11), x, y);
    painter.drawLine(x, y, left, y);
  }
  painter.drawLine(left, y, right, y);
  painter.drawLine(left, y - hierarchy_px(3), left, y + hierarchy_px(3));
}

}  // namespace vecto::ui::windows
