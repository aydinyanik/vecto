#include "workspace_toolbar_dock.hpp"
#include "../system_cursor.hpp"
#include "ui_theme.hpp"

#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <utility>

namespace vecto::ui::windows {
void paint_toolbar_grip(QPainter& painter, const QRect& bounds, Qt::Orientation axis) {
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    // Rounded on the outer side only; the content continues the surface.
    const auto surface = theme_color(QColor(0x1F, 0x22, 0x26));
    painter.setBrush(surface);
    const auto* widget = dynamic_cast<const QWidget*>(painter.device());
    const qreal radius = ui_corner_radius(4, widget);
    painter.drawRoundedRect(bounds, radius, radius);
    painter.fillRect(axis == Qt::Horizontal ? bounds.adjusted(0, bounds.height() / 2, 0, 0)
                                             : bounds.adjusted(bounds.width() / 2, 0, 0, 0), surface);
    // 2 rows x 3 columns on top, 3 rows x 2 columns on the left.
    const int columns = axis == Qt::Horizontal ? 3 : 2;
    const int rows = axis == Qt::Horizontal ? 2 : 3;
    constexpr qreal pitch = 4.0;
    constexpr qreal dot = 2.0;
    const QPointF origin(bounds.width() / 2.0 - ((columns - 1) * pitch + dot) / 2.0,
                         bounds.height() / 2.0 - ((rows - 1) * pitch + dot) / 2.0);
    painter.setBrush(theme_color(QColor(is_light_theme(ui_theme()) ? "#888888" : "#4A4E54")));
    for (int row = 0; row < rows; ++row)
      for (int column = 0; column < columns; ++column)
        painter.drawEllipse(QRectF(origin + QPointF(column * pitch, row * pitch), QSizeF(dot, dot)));
}

namespace {

// Subtle dot grip replacing a toolbar dock's header.
class ToolbarGrip final : public QWidget {
 public:
  ToolbarGrip(ToolbarDock* dock, Qt::Orientation axis) : QWidget(dock), dock_(dock), axis_(axis) {
    setObjectName(QStringLiteral("workspaceToolbarGrip"));
    setCursor(system_cursor(Qt::SizeAllCursor));
    setToolTip(QStringLiteral("Drag to move %1").arg(dock->windowTitle()));
    setAccessibleName(dock->windowTitle());
  }
  void setAxis(Qt::Orientation axis) {
    if (axis_ == axis) return;
    axis_ = axis;
    updateGeometry();
    update();
  }
  QSize sizeHint() const override { return axis_ == Qt::Horizontal ? QSize(24, 12) : QSize(12, 24); }
  QSize minimumSizeHint() const override { return sizeHint(); }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    paint_toolbar_grip(painter, rect(), axis_);
  }
  void mousePressEvent(QMouseEvent* event) override { forwardMouse(event); }
  void mouseMoveEvent(QMouseEvent* event) override { forwardMouse(event); }
  void mouseReleaseEvent(QMouseEvent* event) override { forwardMouse(event); }
  void mouseDoubleClickEvent(QMouseEvent* event) override { forwardMouse(event); }
 private:
  void forwardMouse(QMouseEvent* event) {
    // Release native capture before Qt's endDrag clears the grab-owner pointer.
    if (event->type() == QEvent::MouseButtonRelease && event->button() == Qt::LeftButton &&
        QWidget::mouseGrabber() == this) releaseMouse();
    QMouseEvent mapped(event->type(), dock_->mapFromGlobal(event->globalPosition()),
                       event->globalPosition(), event->button(), event->buttons(),
                       event->modifiers(), event->pointingDevice());
    dock_->sendGripEvent(&mapped);
    // Native tear-off grabs the dock. Keep subsequent real pointer events on
    // the grip so they cannot enter the floating frame's resize handler.
    if (event->buttons() & Qt::LeftButton) {
      if (QWidget::mouseGrabber() != this) grabMouse();
    }
    event->accept();
  }
  ToolbarDock* dock_;
  Qt::Orientation axis_;
};

}  // namespace

ToolbarDock::ToolbarDock(QString title, QWidget* parent) : QDockWidget(std::move(title), parent) {
  setTitleBarWidget(new ToolbarGrip(this, Qt::Vertical));
}

void ToolbarDock::setGripAxis(Qt::Orientation axis) {
  static_cast<ToolbarGrip*>(titleBarWidget())->setAxis(axis);
}

void ToolbarDock::sendGripEvent(QMouseEvent* event) {
  if (!gripEventFilter || !gripEventFilter(event)) sendNativeGripEvent(event);
}

void ToolbarDock::sendNativeGripEvent(QMouseEvent* event) {
  // Grip input belongs to native dock movement, not the floating frame's
  // resize event filter. Events on the frame still take Qt's normal path.
  QDockWidget::event(event);
}

}  // namespace vecto::ui::windows
