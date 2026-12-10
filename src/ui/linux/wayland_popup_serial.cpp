#include "wayland_popup_serial.hpp"

#include <QtGui/QGuiApplication>
#include <QtGui/QWindow>
#include <QtWaylandClient/private/qwaylanddisplay_p.h>
#include <QtWaylandClient/private/qwaylandinputdevice_p.h>
#include <QtWaylandClient/private/qwaylandwindow_p.h>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

bool ensure_wayland_popup_serial(const QWidget& anchor) {
  if (!QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) return true;
  const QWindow* handle = anchor.window()->windowHandle();
  auto* window = handle ? dynamic_cast<QtWaylandClient::QWaylandWindow*>(handle->handle()) : nullptr;
  if (!window) return false;

  QtWaylandClient::QWaylandDisplay* display = window->display();
  if (display->lastInputDevice()) return true;

  // The seat serial follows the latest pointer enter or tablet proximity, which is
  // what a hover over the window has produced. KWin and wlroots accept it for the
  // popup grab; a compositor that refuses dismisses the popup at once.
  QtWaylandClient::QWaylandInputDevice* seat = display->defaultInputDevice();
  if (!seat || seat->serial() == 0) return false;
  display->setLastInputDevice(seat, seat->serial(), window);
  return true;
}

}  // namespace vecto::ui::windows
