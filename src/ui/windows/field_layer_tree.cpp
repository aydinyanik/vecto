#include "field_layer_tree.hpp"
#include <QtCore/QSignalBlocker>

namespace vecto::ui::windows {

FieldLayerRowControls::FieldLayerRowControls(int depth, QToolButton* enabled, QToolButton* mode, QToolButton* extra)
  : depth_(depth), enabled_(enabled), mode_(mode), extra_(extra) {
  setObjectName(QStringLiteral("FieldLayerRowControls"));
  setStyleSheet(QStringLiteral("QWidget#FieldLayerRowControls{background:transparent;}"
      "QToolButton{background:transparent;border:0;padding:0;}"));
  enabled->setParent(this); mode->setParent(this);
  if (extra) extra->setParent(this);
  setFocusPolicy(Qt::NoFocus); setAttribute(Qt::WA_NoSystemBackground);
}

void FieldLayerRowControls::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  enabled_->setGeometry(hierarchy_control_x(kHierarchyEnableLeft, depth_) - 3, (height() - 24) / 2, 24, 24);
  mode_->setGeometry(width() - 100, (height() - 25) / 2, 25, 25);
  if (extra_) extra_->setGeometry(width() - 128, (height() - 25) / 2, 25, 25);
}

FieldLayerTree::FieldLayerTree(QWidget* parent)
  : QTreeWidget(parent) {
  setProperty("hierarchyRows", true); setColumnCount(1); setHeaderHidden(true);
  setRootIsDecorated(false); setIndentation(0); setUniformRowHeights(true);
  setSelectionMode(ExtendedSelection); setDragDropMode(DragDrop);
  setDragEnabled(true); setAcceptDrops(true); setDefaultDropAction(Qt::MoveAction);
  setAutoScroll(true); setAutoExpandDelay(650); setMouseTracking(true);
  setItemDelegate(new HierarchyItemDelegate(this));
  connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { refreshDrop(); });
  const auto expanded = [this](QTreeWidgetItem*) { annotate_hierarchy_rows(*this); refreshDrop(); };
  connect(this, &QTreeWidget::itemExpanded, this, expanded);
  connect(this, &QTreeWidget::itemCollapsed, this, expanded);
}

void FieldLayerTree::setRowControls(QTreeWidgetItem* item, FieldLayerRowControls* controls) {
  controls->setParent(viewport()); controls_.emplace_back(indexFromItem(item), controls);
}

void FieldLayerTree::mousePressEvent(QMouseEvent* event) {
  auto* item = itemAt(event->position().toPoint());
  if (item && event->button() == Qt::LeftButton && item->childCount()) {
    const int x = hierarchy_control_x(kHierarchyDisclosureLeft, item->data(0, kHierarchyDepthRole).toInt());
    if (event->position().x() >= x && event->position().x() < x + hierarchy_px(18)) {
      item->setExpanded(!item->isExpanded()); event->accept(); return;
    }
  }
  QTreeWidget::mousePressEvent(event);
}

void FieldLayerTree::mouseDoubleClickEvent(QMouseEvent* event) {
  if (auto* item = itemAt(event->position().toPoint())) emit itemDoubleClicked(item, 0);
  event->accept();
}

void FieldLayerTree::startDrag(Qt::DropActions supported) {
  dragging_.clear();
  for (auto* item : selectedItems()) {
    bool nested = false;
    for (auto* parent = item->parent(); parent; parent = parent->parent()) nested |= parent->isSelected();
    if (!nested) dragging_.push_back(item);
  }
  std::sort(dragging_.begin(), dragging_.end(), [](auto* a, auto* b) { return a->data(0, Qt::UserRole).toULongLong() < b->data(0, Qt::UserRole).toULongLong(); });
  QModelIndexList rows;
  for (auto* item : dragging_) rows.push_back(indexFromItem(item));
  executeCompactDrag(rows, supported); dragging_.clear(); clearDrop();
}

void FieldLayerTree::dragEnterEvent(QDragEnterEvent* event) { updateDrop(event); }

void FieldLayerTree::dragMoveEvent(QDragMoveEvent* event) {
  QTreeWidget::dragMoveEvent(event); updateDrop(event);
}

void FieldLayerTree::dragLeaveEvent(QDragLeaveEvent* event) { clearDrop(); QTreeWidget::dragLeaveEvent(event); }

void FieldLayerTree::dropEvent(QDropEvent* event) {
  updateDrop(event);
  if (!drop_) return;
  const auto location = *drop_; bool accepted = false;
  if (!dragging_.isEmpty() && event->source() == this) {
    auto* parent = location.parent.isValid() ? itemFromIndex(location.parent) : invisibleRootItem(); int insertion = location.index;
    // Taking the current row out would report a new current row (its neighbour)
    // before `reordered` sees the move, and owners that rebuild on a current-row
    // change would drop the move. The moved rows stay current and selected.
    auto* current = currentItem();
    {
      const QSignalBlocker blocker(this);
      for (auto* item : dragging_) {
        auto* previous = item->parent() ? item->parent() : invisibleRootItem();
        const int index = previous->indexOfChild(item);
        if (previous == parent && index < insertion) --insertion;
        previous->takeChild(index);
      }
      for (auto* item : dragging_) parent->insertChild(insertion++, item);
      if (current) setCurrentItem(current);
      for (auto* item : dragging_) item->setSelected(true);
    }
    if (location.parent.isValid()) setExpanded(location.parent, true);
    accepted = true;
    if (reordered) reordered();
  } else if (const auto id = object_reference_from_mime(event->mimeData()); id && droppedObject) {
    accepted = droppedObject(*id, location);
  } else if (acceptsMime && droppedMime && acceptsMime(*event->mimeData())) {
    accepted = droppedMime(*event->mimeData(), location);
  }
  clearDrop();
  if (accepted) { event->setDropAction(event->source() == this ? Qt::MoveAction : Qt::CopyAction); event->accept(); }
  else event->ignore();
}

void FieldLayerTree::paintEvent(QPaintEvent* event) {
  // Viewport overlays are not persistent cell editors: Qt cannot select a
  // different row merely because the pointer enters one of its controls.
  for (const auto& [index, controls] : controls_) if (controls) {
    const auto rect = index.isValid() ? visualRect(index) : QRect{};
    controls->setGeometry(rect); controls->setVisible(rect.isValid() && rect.intersects(viewport()->rect()));
  }
  setDropIndicatorShown(false); QTreeWidget::paintEvent(event);
  if (drop_) paint_hierarchy_drop(*this, *drop_);
}

void FieldLayerTree::clearDrop() { drop_.reset(); position_.reset(); viewport()->update(); }

void FieldLayerTree::refreshDrop() {
  if (!position_) return;
  drop_ = hierarchy_drop_location(*this, *position_, 0, [](const QModelIndex& row) { return row.flags().testFlag(Qt::ItemIsDropEnabled); });
  for (auto* item : dragging_) if (drop_) {
    for (QModelIndex parent = drop_->parent; parent.isValid(); parent = parent.parent())
      if (itemFromIndex(parent) == item) { drop_.reset(); break; }
  }
  viewport()->update();
}

void FieldLayerTree::updateDrop(QDropEvent* event) {
  const auto id = object_reference_from_mime(event->mimeData());
  const bool other = acceptsMime && acceptsMime(*event->mimeData());
  if ((dragging_.isEmpty() || event->source() != this) && (!id || !acceptsObject || !acceptsObject(*id)) && !other) {
    clearDrop(); event->ignore(); return;
  }
  position_ = event->position().toPoint(); refreshDrop();
  if (drop_) { event->setDropAction(event->source() == this ? Qt::MoveAction : Qt::CopyAction); event->accept(); }
  else event->ignore();
}

QIcon field_layer_mode_icon(bool value) {
  if (!value) return ui_icon(QStringLiteral("contrast"));
  QPixmap pixmap(40, 40); pixmap.setDevicePixelRatio(2); pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap); painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(QColor(210, 215, 222), 1.4));
  painter.drawLine(QPointF(8, 4), QPointF(6, 16)); painter.drawLine(QPointF(14, 4), QPointF(12, 16));
  painter.drawLine(QPointF(4, 8), QPointF(17, 8)); painter.drawLine(QPointF(3, 12), QPointF(16, 12));
  return QIcon(pixmap);
}

}  // namespace vecto::ui::windows
