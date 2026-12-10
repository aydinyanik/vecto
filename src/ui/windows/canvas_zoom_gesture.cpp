#include "canvas_zoom_gesture.hpp"
#include "product_canvas.hpp"
#include "canvas_navigation.hpp"
#include "hotkey_preferences.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPixmap>
#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::ui::windows {
namespace {

// Pixels of right/up travel that multiply the zoom by e (~2.7x).
constexpr double kPixelsPerE = 200.0;

// Fallback when the cursor theme has no zoom-in cursor. A magnifier drawn like
// the Rotate cursor: system cursor size, 32-unit design, black with a white
// outline like the system Move/Scale cursors. The hotspot is the lens center,
// which is also the zoom anchor.
QCursor magnifier_cursor() {
  static QCursor cursor;
  static SystemCursorRaster cached{0, 0.0};
  const auto raster = system_cursor_raster();
  const int size = raster.pixels;
  if (cached.pixels == size && cached.device_pixel_ratio == raster.device_pixel_ratio) return cursor;
  QPixmap pixels(size, size);
  pixels.fill(Qt::transparent);
  QPainter painter(&pixels);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.scale(size / 32.0, size / 32.0);
  painter.setBrush(Qt::NoBrush);
  const QPointF lens(13.0, 13.0);
  for (const auto& [color, width] : {std::pair{QColor(Qt::white), 4.0}, std::pair{QColor(Qt::black), 2.0}}) {
    painter.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
    painter.drawEllipse(lens, 7.5, 7.5);
    painter.drawLine(QPointF(18.5, 18.5), QPointF(26.0, 26.0));
  }
  painter.end();
  pixels.setDevicePixelRatio(raster.device_pixel_ratio);
  const int hotspot = qRound(lens.x() * size / 32.0 / raster.device_pixel_ratio);
  cursor = QCursor(pixels, hotspot, hotspot);
  cached = raster;
  return cursor;
}
} // namespace

QCursor canvas_zoom_cursor() {
  const auto themed = themed_system_cursor("zoom-in");
  return themed ? *themed : magnifier_cursor();
}

double canvas_zoom_factor(QPointF travel) {
  return std::exp(std::clamp((travel.x() - travel.y()) / kPixelsPerE, -12.0, 12.0));
}

CanvasZoomGesture::CanvasZoomGesture(ProductCanvas& canvas)
    : canvas_(canvas), updates_(&canvas, [this](QPointF view) { apply(view); }) {}

void CanvasZoomGesture::begin(QPointF view) {
  auto& c = canvas_;
  // Leaving Qt's implicit capture can send UngrabMouse; grab before going active.
  c.grabMouse();
  const auto projection = c.current_projection();
  start_ = view;
  anchor_world_ = projection.view_to_world({view.x(), view.y()});
  start_scale_ = projection.scale;
  start_camera_ = c.camera_;
  start_fitted_ = c.fit_canvas_view_;
  active_ = true;
  updates_.begin_gesture();
}

void CanvasZoomGesture::apply(QPointF view) {
  if (!active_) return;
  auto& c = canvas_;
  auto camera = canvas_camera_at(c.editor_.frame.scene().artboard_bounds, c.width(), c.height(),
                                 anchor_world_, start_scale_ * canvas_zoom_factor(view - start_));
  // canvas_camera_at centers the anchor; pan is in logical view pixels, so this
  // keeps the pressed point fixed under the cursor even at the zoom limits.
  // A rotated view turns that screen offset back into unrotated view pixels.
  const auto offset = core::make_view_orientation(c.view_rotation(), {})
      .vector_from_screen({start_.x() - c.width() * 0.5, start_.y() - c.height() * 0.5});
  camera.pan.x += offset.x;
  camera.pan.y += offset.y;
  c.apply_navigation(camera, false);
}

void CanvasZoomGesture::finish(QPointF view) {
  updates_.flush(view);
  active_ = false;
  canvas_.releaseMouse();
  if (!mode_) restore_cursor();
}

void CanvasZoomGesture::restore_cursor() {
  if (cursor_) canvas_.setCursor(system_cursor(*cursor_));
  cursor_.reset();
}

void CanvasZoomGesture::cancel() {
  if (!mode_ && !active_ && !cursor_) return;
  const bool restore_camera = active_;
  mode_ = false;
  held_ = false;
  active_ = false;
  updates_.discard();
  if (restore_camera) canvas_.apply_navigation(start_camera_, start_fitted_);
  restore_cursor();
  canvas_.releaseMouse();
}

bool CanvasZoomGesture::key(QKeyEvent* event) {
  auto& c = canvas_;
  if (event->key() == Qt::Key_Escape && engaged()) {
    if (event->type() == QEvent::KeyPress) cancel();
    event->accept();
    return true;
  }
  if (event->type() == QEvent::KeyRelease) {
    if (!held_ || event->key() != key_) return false;
    if (!event->isAutoRepeat()) {
      held_ = false;
      // A drag while holding the key was temporary Zoom; a tap stays sticky.
      if (used_) {
        mode_ = false;
        if (!active_) restore_cursor();
      }
    }
    event->accept();
    return true;
  }
  if (c.editor_.session.text_edit() || c.camera_navigation_mode_ != CameraNavigationMode::edit) return false;
  if (!hotkeys().matches(QStringLiteral("ZoomTool"), *event)) return false;
  if (event->type() == QEvent::KeyPress && !event->isAutoRepeat() && !active_ &&
      !c.active_handle_ && !c.dragging_) {
    c.cancel_move_shortcut();
    c.selection_transform_.cancel();
    mode_ = true;
    held_ = true;
    used_ = false;
    key_ = event->key();
    if (!cursor_) cursor_ = c.cursor();
    c.setFocus(Qt::ShortcutFocusReason);
    c.setCursor(canvas_zoom_cursor());
    c.status_changed_(QStringLiteral("Zoom: drag anywhere; right/up zooms in, left/down zooms out. Escape cancels."));
  }
  event->accept();
  return true;
}

bool CanvasZoomGesture::pointer(QMouseEvent* event) {
  auto& c = canvas_;
  if ((!mode_ && !active_) || c.panning_) return false;
  if (!active_ && event->type() != QEvent::MouseMove && event->button() != Qt::LeftButton) return false;
  if (vecto::ui::TabletInput::parked_pointer(*event)) return true;
  c.pointer_view_ = event->position();
  if (event->type() == QEvent::MouseButtonPress && event->button() == Qt::LeftButton && !active_) {
    used_ = true;
    begin(event->position());
  } else if (event->type() == QEvent::MouseMove && active_) {
    updates_.offer(event->position());
  } else if (event->type() == QEvent::MouseButtonRelease && event->button() == Qt::LeftButton && active_) {
    finish(event->position());
  }
  event->accept();
  return true;
}

void CanvasZoomGesture::event(QEvent* event) {
  if (!engaged()) return;
  const auto type = event->type();
  if (type == QEvent::Hide || type == QEvent::WindowDeactivate || type == QEvent::FocusOut ||
      (type == QEvent::UngrabMouse && active_)) {
    cancel();
  }
}
} // namespace vecto::ui::windows
