#pragma once
#include "reference_path_field.hpp"
#include "reference_tree.hpp"
#include "ui_theme_colors.hpp"
#include <QtCore/QPersistentModelIndex>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QStyledItemDelegate>

namespace vecto::ui::windows {
class ReferenceThumbnailDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  std::function<QPixmap(int, int)> thumbnail;
  std::function<void(int, QPoint)> preview;
  static QRect thumbnail_rect(QRect cell) { return {cell.left() + 4, cell.center().y() - 14, 40, 28}; }
  static bool source(const QModelIndex& index) {
    return index.column() == 0 && index.data(Qt::UserRole).isValid() && index.data(Qt::UserRole + 1).toInt() == -1;
  }
  QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex& index) const override {
    if (index.column() == 0 && index.data(kReferenceFolderRole).isValid()) return new QLineEdit(parent);
    return index.column() == 4 && index.siblingAtColumn(0).data(Qt::UserRole).isValid() ? new ReferencePathEdit(parent) : nullptr;
  }
  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    auto size = QStyledItemDelegate::sizeHint(option, index);
    if (source(index) || index.data(kReferenceFolderRole).isValid()) size.setHeight(std::max(size.height(), 36));
    return size;
  }
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    if (!source(index)) { QStyledItemDelegate::paint(painter, option, index); return; }
    auto label = option; label.rect.adjust(50, 0, 0, 0); QStyledItemDelegate::paint(painter, label, index);
    const auto area = thumbnail_rect(option.rect); painter->save(); painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QColor("#505661")); painter->setBrush(QColor("#191b20"));
    const qreal radius = ui_corner_radius(4, option.widget);
    painter->drawRoundedRect(area, radius, radius);
    const auto pixmap = thumbnail ? thumbnail(index.data(Qt::UserRole).toInt(), int(48 * painter->device()->devicePixelRatioF())) : QPixmap{};
    if (!pixmap.isNull()) {
      const auto size = QSizeF(pixmap.size()).scaled(area.size() - QSize(2, 2), Qt::KeepAspectRatio);
      const QRectF target(QPointF(area.center()) - QPointF(size.width()/2, size.height()/2), size);
      painter->setRenderHint(QPainter::SmoothPixmapTransform); painter->drawPixmap(target, pixmap, pixmap.rect());
    } else {
      painter->setPen(QColor("#aab4c2")); auto font = painter->font(); font.setPixelSize(11); painter->setFont(font);
      painter->drawText(area, Qt::AlignCenter, index.data(Qt::UserRole + 4).toString());
    }
    painter->restore();
  }
  bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option, const QModelIndex& index) override {
    if (source(index) && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease)) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() == Qt::LeftButton && thumbnail_rect(option.rect).contains(mouse->position().toPoint())) {
        if (event->type() == QEvent::MouseButtonPress) pressed_ = index;
        else { if (pressed_ == index && preview) preview(index.data(Qt::UserRole).toInt(), mouse->globalPosition().toPoint()); pressed_ = QModelIndex{}; }
        return true;
      }
    }
    if (event->type() == QEvent::MouseButtonRelease) pressed_ = QModelIndex{};
    return QStyledItemDelegate::editorEvent(event, model, option, index);
  }
 private:
  QPersistentModelIndex pressed_;
};
}
