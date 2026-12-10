#include "wayland_pointer_position.hpp"

#include <QtGui/QGuiApplication>
#include <QtGui/QWindow>
#include <QtWaylandClient/private/qwaylanddisplay_p.h>
#include <QtWaylandClient/private/qwaylandinputdevice_p.h>
#include <QtWaylandClient/private/qwaylandwindow_p.h>

namespace vecto::ui {

std::optional<QPointF> wayland_pointer_position(const QWindow& window) {
  if (!QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) return std::nullopt;
  auto* platform_window = dynamic_cast<QtWaylandClient::QWaylandWindow*>(window.handle());
  if (!platform_window) return std::nullopt;

  QtWaylandClient::QWaylandInputDevice* seat = platform_window->display()->defaultInputDevice();
  QtWaylandClient::QWaylandWindow* focus = seat ? seat->pointerFocus() : nullptr;
  if (!focus) return std::nullopt;

  // The same mapping Qt Wayland applies to an ordinary motion event.
  const QPointF surface_position = seat->pointerSurfacePosition();
  const QPoint whole = surface_position.toPoint();
  return QPointF(focus->mapToGlobal(whole)) + (surface_position - whole);
}

}  // namespace vecto::ui
