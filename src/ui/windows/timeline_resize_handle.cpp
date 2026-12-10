#include "timeline_resize_handle.hpp"
#include "../system_cursor.hpp"
#include "ui_theme_colors.hpp"

namespace vecto::ui::windows {

TimelineResizeHandle::TimelineResizeHandle(application::WorkspaceState& workspace,
    std::function<void()> changed, std::function<void()> committed, QWidget* parent)
  : ResizeEdge(Qt::Horizontal, parent), workspace_(workspace), changed_(std::move(changed)),
      committed_(std::move(committed)),
      pointer_updates_(this, [this](QPointF point) { apply_drag_sample(point); }) {
  setObjectName(QStringLiteral("timelineResizeHandle"));
  setAccessibleName(QStringLiteral("Resize timeline"));
  setAccessibleDescription(QStringLiteral(
      "Drag up to enlarge the timeline, down to shrink. Arrow keys resize; "
      "Escape cancels; double-click restores the default height."));
  setCursor(system_cursor(Qt::SizeVerCursor));
  setFocusPolicy(Qt::StrongFocus);
  setMouseTracking(true);
  setAttribute(Qt::WA_OpaquePaintEvent);
}

void TimelineResizeHandle::setDisplayedHeight(int height) noexcept { displayed_height_ = height; }

void TimelineResizeHandle::paintEvent(QPaintEvent* event) {
  // Own every pixel in the reserved strip; never sample the native canvas or
  // a previous ruler position through a transparent overlap during resizing.
  {
    QPainter painter(this);
    painter.fillRect(rect(), workspace_gutter_color());
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(neutral_theme_color(QColor("#1E2125")));
    const qreal radius = ui_corner_radius(4, this);
    painter.drawRoundedRect(QRect(1, 1, width() - 2, height() + 4), radius, radius);
  }
  ResizeEdge::paintEvent(event);
}

void TimelineResizeHandle::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) return;
  original_height_ = workspace_.timeline_height;
  drag_height_ = displayed_height_;
  press_y_ = event->globalPosition().y();
  dragging_ = true;
  pointer_updates_.begin_gesture();
  setFocus(Qt::MouseFocusReason); grabMouse(); update();
}

void TimelineResizeHandle::mouseMoveEvent(QMouseEvent* event) {
  if (!dragging_) { update(); return; }
  pointer_updates_.offer(event->globalPosition());
}

void TimelineResizeHandle::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || !dragging_) return;
  pointer_updates_.flush(event->globalPosition());
  dragging_ = false; releaseMouse(); committed_(); update();
}

void TimelineResizeHandle::mouseDoubleClickEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) return;
  pointer_updates_.discard();
  dragging_ = false;
  if (mouseGrabber() == this) releaseMouse();
  workspace_.timeline_height = 260;
  changed_(); committed_(); update();
}

void TimelineResizeHandle::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && dragging_) { cancel(); return; }
  if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
    const int step = event->modifiers().testFlag(Qt::ShiftModifier) ? 64 : 16;
    workspace_.timeline_height = displayed_height_;
    application::resize_timeline(workspace_, event->key() == Qt::Key_Up ? step : -step,
                                  window()->height());
    changed_(); committed_(); update(); return;
  }
  event->accept();
}

void TimelineResizeHandle::hideEvent(QHideEvent* event) {
  if (dragging_) cancel();
  QWidget::hideEvent(event);
}

void TimelineResizeHandle::apply_drag_sample(QPointF global) {
  if (!dragging_) return;
  const int previous_height = workspace_.timeline_height;
  workspace_.timeline_height = drag_height_;
  application::resize_timeline(workspace_, static_cast<int>(
      std::clamp(press_y_ - global.y(), -16384.0, 16384.0)), window()->height());
  if (workspace_.timeline_height != previous_height) { changed_(); update(); }
}

void TimelineResizeHandle::cancel() {
  pointer_updates_.discard();
  dragging_ = false; releaseMouse();
  workspace_.timeline_height = original_height_;
  changed_(); update();
}

}  // namespace vecto::ui::windows
