#pragma once

#include <QtCore/QObject>
#include <QtCore/QModelIndex>

class QMenu;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
class HierarchyTree;

// Tree-owned folding keyboard and menu commands; never edits artwork.
class HierarchyFolding final : public QObject {
 public:
  HierarchyFolding(HierarchyTree& tree, core::EditorServices& editor);
  void addActions(QMenu& menu);
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
 private:
  QModelIndexList roots(bool selected) const;
  void invoke(const QString& id);
  HierarchyTree& tree_;
  core::EditorServices& editor_;
};
}  // namespace vecto::ui::windows
