#include "reference_tree.hpp"
#include "ui_theme_colors.hpp"
#include <QtCore/QDataStream>
#include <QtCore/QIODevice>
#include <QtCore/QUuid>
#include <QtGui/QDrag>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDragLeaveEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QTreeWidgetItemIterator>
#include <set>

namespace vecto::ui::windows {
namespace {
constexpr auto mime_type = "application/x-vecto-reference-organization";
bool structural(const QTreeWidgetItem* item) {
  return item && (item->data(0, kReferenceFolderRole).isValid() ||
      (item->data(0, Qt::UserRole).isValid() && item->data(0, Qt::UserRole + 1).toInt() == -1));
}
}
ReferenceTree::ReferenceTree(QWidget* parent) : QTreeWidget(parent), token_(QUuid::createUuid().toByteArray()) {
  setDragDropMode(QAbstractItemView::DragDrop); setDefaultDropAction(Qt::MoveAction);
  setDropIndicatorShown(false); setAutoExpandDelay(650); setAutoScroll(true);
  setIndentation(kHierarchyDepthIndent); setIconSize({24, 24});
}
void ReferenceTree::setOrganized(bool value) {
  organized_ = value; setDragEnabled(value); setAcceptDrops(value); viewport()->setAcceptDrops(value);
}
QStringList ReferenceTree::mimeTypes() const { return {mime_type}; }
QMimeData* ReferenceTree::mimeData(const QList<QTreeWidgetItem*>& items) const {
  QStringList keys;
  for (QTreeWidgetItemIterator it(const_cast<ReferenceTree*>(this)); *it; ++it) {
    auto* item = *it;
    if (!structural(item) || !items.contains(item) || item->isHidden()) continue;
    bool nested{};
    for (auto* parent = item->parent(); parent; parent = parent->parent()) nested |= items.contains(parent);
    if (!nested) keys.push_back(item->data(0, Qt::UserRole + 2).toString());
  }
  QByteArray bytes; QDataStream stream(&bytes, QIODevice::WriteOnly); stream << token_ << keys;
  auto* mime = new QMimeData; mime->setData(mime_type, bytes); return mime;
}
QList<QTreeWidgetItem*> ReferenceTree::draggedItems(const QMimeData* mime) const {
  if (!organized_ || !mime || !mime->hasFormat(mime_type)) return {};
  const auto bytes = mime->data(mime_type); if (bytes.size() > 8 * 1024 * 1024) return {};
  QDataStream stream(bytes); QByteArray token; QStringList keys; stream >> token >> keys;
  if (stream.status() != QDataStream::Ok || token != token_ || keys.isEmpty()) return {};
  const std::set<QString> wanted(keys.begin(), keys.end());
  QList<QTreeWidgetItem*> items;
  for (QTreeWidgetItemIterator it(const_cast<ReferenceTree*>(this)); *it; ++it)
    if (structural(*it) && wanted.contains((*it)->data(0, Qt::UserRole + 2).toString())) items.push_back(*it);
  if (items.size() != keys.size()) return {};
  return items;
}
std::optional<HierarchyDropLocation> ReferenceTree::location(QPoint point, const QList<QTreeWidgetItem*>& items) const {
  if (items.isEmpty()) return {};
  auto result = hierarchy_drop_location(*this, point, 0, [](const QModelIndex& row) { return row.data(kReferenceFolderRole).isValid(); });
  if (!result) return {};
  for (QModelIndex parent = result->parent; parent.isValid(); parent = parent.parent())
    if (items.contains(itemFromIndex(parent))) return {};
  return result;
}
void ReferenceTree::startDrag(Qt::DropActions) {
  if (!organized_) return;
  auto* mime = mimeData(selectedItems()); const auto items = draggedItems(mime);
  if (items.isEmpty()) { delete mime; return; }
  QDrag drag(this); drag.setMimeData(mime);
  QPixmap ghost(250, 34); ghost.fill(Qt::transparent); QPainter painter(&ghost);
  painter.setRenderHint(QPainter::Antialiasing); painter.setPen(QColor("#5a4934")); painter.setBrush(QColor("#272825"));
  painter.drawRoundedRect(ghost.rect().adjusted(1, 1, -1, -1), ui_corner_radius(6, this), ui_corner_radius(6, this));
  painter.setPen(QColor("#f0e7dd"));
  painter.drawText(ghost.rect().adjusted(10, 0, -10, 0), Qt::AlignVCenter,
      painter.fontMetrics().elidedText(items.size() == 1 ? items.front()->text(0) : QString("%1 items").arg(items.size()), Qt::ElideRight, 230));
  painter.end(); drag.setPixmap(ghost); drag.setHotSpot({10, 17});
  dragging_ = true; drag.exec(Qt::MoveAction, Qt::MoveAction); dragging_ = false;
  drop_.reset(); viewport()->update();
}
void ReferenceTree::dragEnterEvent(QDragEnterEvent* event) {
  if (draggedItems(event->mimeData()).isEmpty()) { event->ignore(); return; }
  event->setDropAction(Qt::MoveAction); event->accept();
}
void ReferenceTree::dragMoveEvent(QDragMoveEvent* event) {
  QTreeWidget::dragMoveEvent(event); // Shared Qt auto-scroll / hover expansion.
  drop_ = location(event->position().toPoint(), draggedItems(event->mimeData()));
  if (drop_) { event->setDropAction(Qt::MoveAction); event->accept(); } else event->ignore();
  viewport()->update();
}
void ReferenceTree::dragLeaveEvent(QDragLeaveEvent* event) {
  drop_.reset(); QTreeWidget::dragLeaveEvent(event); viewport()->update();
}
void ReferenceTree::dropEvent(QDropEvent* event) {
  const auto items = draggedItems(event->mimeData()); const auto target = location(event->position().toPoint(), items);
  drop_.reset(); viewport()->update();
  if (target && move_rows && move_rows(items, itemFromIndex(target->parent), target->index)) {
    event->setDropAction(Qt::MoveAction); event->accept();
  } else event->ignore();
}
void ReferenceTree::paintEvent(QPaintEvent* event) {
  QTreeWidget::paintEvent(event); if (drop_) paint_hierarchy_drop(*this, *drop_);
}
void ReferenceTree::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_N && event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) && create_folder) {
    create_folder(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Delete && organized_ && remove_folders) { remove_folders(); event->accept(); return; }
  QTreeWidget::keyPressEvent(event);
}
} // namespace vecto::ui::windows
