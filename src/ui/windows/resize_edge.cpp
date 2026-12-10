#include "resize_edge.hpp"

namespace vecto::ui::windows {

ResizeEdge::ResizeEdge(Qt::Orientation orientation, QWidget* parent)
  : QFrame(parent), orientation_(orientation) {
  setMouseTracking(true);
  // This is a transparent child, not a translucent window. Keep Qt's normal
  // background restoration so moving/shrinking the hover stroke cannot leave
  // old pixels in the backing store. Override the global opaque QFrame theme.
  setStyleSheet(QStringLiteral("background:transparent;border:0;"));
  setAutoFillBackground(false);
}

void ResizeEdge::enterEvent(QEnterEvent* event) {
  hovered_ = true; update(); QFrame::enterEvent(event);
}

void ResizeEdge::leaveEvent(QEvent* event) {
  hovered_ = false; update(); QFrame::leaveEvent(event);
}

void ResizeEdge::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setPen(QPen(QColor(hovered_ ? "#A8784F" : "#323232"), hovered_ ? 2 : 1));
  if (orientation_ == Qt::Horizontal)
    painter.drawLine(0, height() / 2, width(), height() / 2);
  else
    painter.drawLine(width() / 2, 0, width() / 2, height());
}

}  // namespace vecto::ui::windows
