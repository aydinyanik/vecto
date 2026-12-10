#pragma once
#include <QtCore/QObject>
#include <QtCore/QPersistentModelIndex>

namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
class HierarchyTree;

// Owned by the tree; borrows its editor for the lifetime of the view.
class FilterLayerReachBracket final : public QObject {
 public:
  FilterLayerReachBracket(HierarchyTree& tree, const core::EditorServices& editor);
  void paint() const;
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
 private:
  HierarchyTree& tree_;
  const core::EditorServices& editor_;
  QPersistentModelIndex hovered_;
};
}  // namespace vecto::ui::windows
