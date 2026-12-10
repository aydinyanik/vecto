#pragma once
#include "hierarchy_tree_style.hpp"
#include <QtCore/QPersistentModelIndex>
#include <QtWidgets/QTreeView>
#include <optional>

namespace vecto::ui::windows {
enum class HierarchyDropPosition { above, inside, below };
struct HierarchyDropLocation {
  QPersistentModelIndex anchor;
  QPersistentModelIndex parent;
  HierarchyDropPosition position{HierarchyDropPosition::below};
  int index{};
  int depth{};
};

QModelIndex hierarchy_last_visible_descendant(const QTreeView& tree, QModelIndex row);

// One viewport-space resolver for Object Manager objects and owner-local layer
// trees. Horizontal intent controls outdenting; an after gap follows the branch.
template<class CanParent>
std::optional<HierarchyDropLocation> hierarchy_drop_location(
    const QTreeView& tree, QPoint point, int minimum_depth, CanParent can_parent) {
  const auto* model = tree.model();
  // Rows are resolved by their first column, whichever column was hit.
  auto row = tree.indexAt(point).siblingAtColumn(0);
  const bool below_tree = !row.isValid();
  if (below_tree) {
    for (int i = model->rowCount() - 1; i >= 0; --i)
      if (!tree.isRowHidden(i, {})) {
        row = hierarchy_last_visible_descendant(tree, model->index(i, 0)); break;
      }
    if (row.isValid() && point.y() < tree.visualRect(row).bottom()) return std::nullopt;
  }
  if (!row.isValid()) return HierarchyDropLocation{{}, {}, HierarchyDropPosition::below,
                                                   model->rowCount(), minimum_depth};
  const QRect hovered = tree.visualRect(row);
  const int margin = std::max(2, hovered.height() / 4);
  auto position = below_tree ? HierarchyDropPosition::below
      : point.y() < hovered.top() + margin ? HierarchyDropPosition::above
      : point.y() > hovered.bottom() - margin ? HierarchyDropPosition::below : HierarchyDropPosition::inside;
  while (row.isValid() && !row.data(kHierarchyStyledRole).toBool()) {
    row = row.parent(); position = HierarchyDropPosition::below;
  }
  if (!row.isValid()) return std::nullopt;
  int depth = row.data(kHierarchyDepthRole).toInt();
  if (position == HierarchyDropPosition::inside && (!can_parent(row) ||
      (depth > 0 && point.x() < hierarchy_control_x(kHierarchyEnableLeft, depth))))
    position = point.y() < hovered.center().y() ? HierarchyDropPosition::above : HierarchyDropPosition::below;
  if (position != HierarchyDropPosition::inside) {
    const int requested_depth = std::max(minimum_depth, (point.x() - kHierarchyEnableLeft) / kHierarchyDepthIndent);
    while (depth > requested_depth && row.parent().isValid() && depth > minimum_depth) {
      row = row.parent(); depth = row.data(kHierarchyDepthRole).toInt();
    }
  }
  // Object Manager artboards remain roots; all gaps on their row enter them.
  if (depth < minimum_depth || position == HierarchyDropPosition::inside)
    return HierarchyDropLocation{row, row, HierarchyDropPosition::inside, model->rowCount(row), depth + 1};
  return HierarchyDropLocation{row, row.parent(), position,
                               row.row() + (position == HierarchyDropPosition::below ? 1 : 0), depth};
}

void paint_hierarchy_drop(QTreeView& tree, const HierarchyDropLocation& preview);
} // namespace vecto::ui::windows
