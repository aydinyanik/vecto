#pragma once

#include <QtCore/QModelIndex>

namespace vecto::ui::windows {

class HierarchyTree;

// Reveal the row, retaining its folds. Center it where scrolling permits, moving
// it up to make room for its visible descendants (to the top for a tall branch).
void frame_hierarchy_row(HierarchyTree& tree, const QModelIndex& row);

// Recursively fold/unfold object and artboard branches, including hidden ones.
// Independent Style/FX disclosure, document selection and history are preserved.
void set_hierarchies_expanded(HierarchyTree& tree, const QModelIndexList& roots, bool expanded);

}  // namespace vecto::ui::windows
