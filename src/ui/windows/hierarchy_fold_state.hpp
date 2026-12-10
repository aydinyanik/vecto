#pragma once

#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <cstdint>

class QModelIndex;
class QTreeView;
namespace vecto::core { class SessionCommands; }

namespace vecto::ui::windows {
class HierarchyModel;

// Owned by the tree; borrows its model and the document session. Only disclosure
// changes write file view metadata, so ordinary refreshes never scan the tree.
class HierarchyFoldState final : public QObject {
 public:
  HierarchyFoldState(QTreeView& tree, HierarchyModel& model, core::SessionCommands& session);
  bool beginSync(QSet<QString>& collapsed_tags);
  void endSync() noexcept;
  [[nodiscard]] bool initiallyExpanded(const QModelIndex& row) const;
  void saveTags(const QSet<QString>& collapsed_tags);

 private:
  HierarchyModel& model_;
  core::SessionCommands& session_;
  std::uint64_t generation_{~std::uint64_t{}};
  QSet<QString> saved_tags_;
  bool restoring_{};
};
}  // namespace vecto::ui::windows
