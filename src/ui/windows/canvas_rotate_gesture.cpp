#include "canvas_rotate_gesture.hpp"

#include "hotkey_preferences.hpp"
#include "product_canvas.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"

#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QTabletEvent>

#include <cmath>
#include <numbers>

namespace vecto::ui::windows {
namespace {

constexpr double kSnapDegrees = 15.0;
// Closer than this to the viewport center the swept angle is unstable.
constexpr double kDeadZonePixels = 6.0;

}  // namespace

CanvasRotateGesture::CanvasRotateGesture(ProductCanvas& canvas)
    : canvas_(canvas), updates_(&canvas, [this](QPointF view) { apply(view); }) {}

double CanvasRotateGesture::angle_at(QPointF view) const {
  // Screen y points down, so atan2 grows clockwise like the view angle.
  const QPointF center(canvas_.width() * 0.5, canvas_.height() * 0.5);
  return std::atan2(view.y() - center.y(), view.x() - center.x()) * 180.0 / std::numbers::pi;
}

bool CanvasRotateGesture::press(QMouseEvent* event) {
  auto& c = canvas_;
  // A Wayland pen side button can press at the parked mouse pointer.
  const QPointF view = vecto::ui::TabletInput::parked_pointer(*event)
      ? c.mapFromGlobal(QPointF(vecto::ui::TabletInput::cursor_position()))
      : event->position();
  if (!begin(view, event->button(), event->modifiers())) return false;
  event->accept();
  return true;
}

bool CanvasRotateGesture::begin(QPointF view, Qt::MouseButton button,
                                Qt::KeyboardModifiers modifiers) {
  auto& c = canvas_;
  if (active_ || !c.view_rotation_supported()) return false;
  if (!hotkeys().gesture(QStringLiteral("CanvasRotate"), hotkey_mouse_trigger(button), modifiers,
                         c.navigation_held_keys_)) {
    return false;
  }
  // Leaving Qt's implicit capture can send UngrabMouse; grab before going active.
  if (c.mouseGrabber() != &c) c.grabMouse();
  button_ = button;
  start_ = view;
  latest_ = view;
  start_angle_ = angle_at(view);
  start_rotation_ = c.view_rotation();
  snap_ = modifiers.testFlag(Qt::ControlModifier);
  active_ = true;
  if (!cursor_) cursor_ = c.cursor();
  c.setCursor(system_cursor(c.cursor_for_handle(TransformHandle::rotate)));
  c.status_changed_(QStringLiteral(
      "Rotate View: drag around the center. Ctrl snaps to 15°. Escape restores the angle."));
  updates_.begin_gesture();
  return true;
}

void CanvasRotateGesture::apply(QPointF view) {
  if (!active_) return;
  latest_ = view;
  const QPointF center(canvas_.width() * 0.5, canvas_.height() * 0.5);
  const QPointF from_center = view - center;
  if (std::hypot(from_center.x(), from_center.y()) < kDeadZonePixels) return;
  double degrees = start_rotation_.degrees + angle_at(view) - start_angle_;
  if (snap_) degrees = std::round(degrees / kSnapDegrees) * kSnapDegrees;
  canvas_.set_view_rotation({degrees, start_rotation_.flip}, false);
}

void CanvasRotateGesture::finish(QPointF view) {
  updates_.flush(view);
  active_ = false;
  button_ = Qt::NoButton;
  if (canvas_.mouseGrabber() == &canvas_) canvas_.releaseMouse();
  if (cursor_) canvas_.setCursor(*cursor_);
  cursor_.reset();
  canvas_.set_view_rotation(canvas_.view_rotation(), true);
}

void CanvasRotateGesture::cancel() {
  if (!active_) return;
  active_ = false;
  button_ = Qt::NoButton;
  updates_.discard();
  if (canvas_.mouseGrabber() == &canvas_) canvas_.releaseMouse();
  if (cursor_) canvas_.setCursor(*cursor_);
  cursor_.reset();
  canvas_.set_view_rotation(start_rotation_, true);
}

bool CanvasRotateGesture::pointer(QMouseEvent* event) {
  if (!active_) return false;
  const bool parked = vecto::ui::TabletInput::parked_pointer(*event);
  if (event->type() == QEvent::MouseButtonRelease && event->button() == button_) {
    // A pen side button releases at the parked mouse pointer; that release
    // still ends the drag, at the pen's last position.
    finish(parked ? latest_ : event->position());
  } else if (event->type() == QEvent::MouseMove && !parked) {
    latest_ = event->position();
    updates_.offer(latest_);
  }
  event->accept();
  return true;
}

bool CanvasRotateGesture::tablet(QTabletEvent* event) {
  const auto type = event->type();
  if (!active_) {
    if (type != QEvent::TabletPress) return false;
    if (!begin(event->position(), event->button(), event->modifiers())) return false;
    event->accept();
    return true;
  }
  if (type == QEvent::TabletMove) {
    // The side button can come up without a release reaching the canvas.
    if (!event->buttons().testFlag(button_)) {
      finish(event->position());
    } else {
      latest_ = event->position();
      updates_.offer(latest_);
    }
  } else if (type == QEvent::TabletRelease && event->button() == button_) {
    finish(event->position());
  }
  event->accept();
  return true;
}

bool CanvasRotateGesture::key(QKeyEvent* event) {
  if (!active_) return false;
  if (event->key() == Qt::Key_Escape) {
    if (event->type() == QEvent::KeyPress) cancel();
    event->accept();
    return true;
  }
  if (event->key() == Qt::Key_Control) {
    snap_ = event->type() == QEvent::KeyPress;
    apply(latest_);
    event->accept();
    return true;
  }
  return false;
}

void CanvasRotateGesture::event(QEvent* event) {
  if (!active_) return;
  const auto type = event->type();
  if (type == QEvent::Hide || type == QEvent::WindowDeactivate || type == QEvent::FocusOut ||
      type == QEvent::UngrabMouse) {
    cancel();
  }
}

}  // namespace vecto::ui::windows
