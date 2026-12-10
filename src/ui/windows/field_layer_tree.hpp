#pragma once
#include "ui_icons.hpp"
#include "hierarchy_drop_geometry.hpp"
#include "object_reference_picker.hpp"
#include <QtGui/QDrag>
#include <QDrag>
#include <QDragEnterEvent>
#include <QScrollBar>
#include <QToolButton>
#include <QtWidgets/QTreeWidget>
#include <QtGui/QDropEvent>
#include <QtGui/QPainter>
#include <functional>
#include <map>

namespace vecto::ui::windows {
// A row's leading Enable toggle and trailing mode button; `extra` (optional) sits
// just before the mode button (a Lens Flare row's Solo toggle).
class FieldLayerRowControls final : public QWidget {
public:
  FieldLayerRowControls(int depth, QToolButton* enabled, QToolButton* mode, QToolButton* extra = nullptr);
protected:
  void resizeEvent(QResizeEvent* event) override;
private:
  int depth_{}; QToolButton* enabled_{}; QToolButton* mode_{}; QToolButton* extra_{};
};

class FieldLayerTree final : public QTreeWidget {
public:
  explicit FieldLayerTree(QWidget* parent = nullptr);
  std::function<void()> reordered;
  std::function<bool(const core::Uuid&)> acceptsObject;
  std::function<bool(const core::Uuid&, const HierarchyDropLocation&)> droppedObject;
  // Other payloads the owner accepts (a Lens Flare library element kind).
  std::function<bool(const QMimeData&)> acceptsMime;
  std::function<bool(const QMimeData&, const HierarchyDropLocation&)> droppedMime;
  void setRowControls(QTreeWidgetItem* item, FieldLayerRowControls* controls);
protected:
  void mousePressEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void startDrag(Qt::DropActions supported) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
private:
  void clearDrop();
  void refreshDrop();
  void updateDrop(QDropEvent* event);
  QList<QTreeWidgetItem*> dragging_;
  std::optional<QPoint> position_;
  std::optional<HierarchyDropLocation> drop_;
  std::vector<std::pair<QPersistentModelIndex, QPointer<FieldLayerRowControls>>> controls_;
#include "hierarchy_tree_drag.inc"
};
QIcon field_layer_mode_icon(bool value);
} // namespace vecto::ui::windows
