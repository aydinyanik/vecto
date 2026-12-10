#include "hierarchy_navigation.hpp"

#include "hierarchy_tree.hpp"

#include <QtCore/QSet>
#include <QtWidgets/QScrollBar>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

bool descendant_of(QModelIndex row, const QModelIndex& ancestor) {
  for (row = row.parent(); row.isValid(); row = row.parent())
    if (row == ancestor) return true;
  return false;
}

}  // namespace

void frame_hierarchy_row(HierarchyTree& tree, const QModelIndex& row) {
  if (!row.isValid()) return;
  for (auto parent = row.parent(); parent.isValid(); parent = parent.parent())
    tree.setExpanded(parent, true);
  tree.setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  tree.doItemsLayout();
  const int height = tree.viewport()->height();
  const int row_height = tree.visualRect(row).height();
  if (height <= 0 || row_height <= 0) return;

  int branch_height = row_height;
  // Only inspect enough visible rows to fill the viewport, even for huge trees.
  for (auto child = tree.indexBelow(row);
       child.isValid() && branch_height < height && descendant_of(child, row);
       child = tree.indexBelow(child))
    branch_height += tree.visualRect(child).height();
  const int top = std::max(0, std::min((height - row_height) / 2, height - branch_height));
  auto* scroll = tree.verticalScrollBar();
  scroll->setValue(scroll->value() + tree.visualRect(row).top() - top);
}

void set_hierarchies_expanded(HierarchyTree& tree, const QModelIndexList& roots, bool expanded) {
  auto pending = roots;
  QSet<QModelIndex> visited;
  const auto& model = tree.hierarchyModel();
  while (!pending.empty()) {
    const auto row = pending.takeLast();
    const auto* key = model.rowKey(row);
    if (!key || !hierarchy_owner_kind(key->kind) || visited.contains(row)) continue;
    visited.insert(row);
    tree.setExpanded(row, expanded);
    for (int i = 0; i < model.rowCount(row); ++i) {
      const auto child = model.index(i, 0, row);
      const auto* child_key = model.rowKey(child);
      if (child_key && hierarchy_owner_kind(child_key->kind)) pending.push_back(child);
    }
  }
}

}  // namespace vecto::ui::windows
