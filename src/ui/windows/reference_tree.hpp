#pragma once
#include "hierarchy_drop_geometry.hpp"
#include <QtCore/QMimeData>
#include <functional>

namespace vecto::ui::windows {
inline constexpr int kReferenceFolderRole = Qt::UserRole + 5;
inline constexpr int kReferenceOrderRole = Qt::UserRole + 6;
inline constexpr int kReferenceColorRole = Qt::UserRole + 7;
// A Data Source's "Used by" row: the reading object's id.
inline constexpr int kReferenceReaderRole = Qt::UserRole + 8;
class ReferenceTree final : public QTreeWidget {
 public:
  explicit ReferenceTree(QWidget* parent = nullptr);
  std::function<bool(const QList<QTreeWidgetItem*>&, QTreeWidgetItem*, int)> move_rows;
  std::function<void()> create_folder, remove_folders;
  void setOrganized(bool);
  [[nodiscard]] bool dragging() const { return dragging_; }
  QMimeData* mimeData(const QList<QTreeWidgetItem*>&) const override;
  QStringList mimeTypes() const override;
 protected:
  void startDrag(Qt::DropActions) override;
  void dragEnterEvent(QDragEnterEvent*) override;
  void dragMoveEvent(QDragMoveEvent*) override;
  void dragLeaveEvent(QDragLeaveEvent*) override;
  void dropEvent(QDropEvent*) override;
  void paintEvent(QPaintEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
 private:
  QList<QTreeWidgetItem*> draggedItems(const QMimeData*) const;
  std::optional<HierarchyDropLocation> location(QPoint, const QList<QTreeWidgetItem*>&) const;
  QByteArray token_;
  std::optional<HierarchyDropLocation> drop_;
  bool organized_{true}, dragging_{};
};
} // namespace vecto::ui::windows
