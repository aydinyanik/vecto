#include "window_move.hpp"

#include <QtCore/QPoint>
#include <QtGui/QGuiApplication>
#include <QtGui/QWindow>
#include <QtGui/qguiapplication_platform.h>
#include <QtWidgets/QWidget>

#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include <algorithm>

namespace vecto::ui::linux_platform {
namespace {

constexpr long move_direction = 8;    // _NET_WM_MOVERESIZE_MOVE
constexpr long cancel_direction = 11;  // _NET_WM_MOVERESIZE_CANCEL

bool supports_window_move(Display* display, Window root, Atom move_atom) {
  const Atom supported_atom = XInternAtom(display, "_NET_SUPPORTED", True);
  if (!supported_atom) return false;
  Atom type{};
  int format{};
  unsigned long count{}, remaining{};
  unsigned char* data{};
  const int status = XGetWindowProperty(display, root, supported_atom, 0, 1024, False,
                                       XA_ATOM, &type, &format, &count, &remaining, &data);
  const auto* atoms = reinterpret_cast<const Atom*>(data);
  const bool supported = status == Success && type == XA_ATOM && format == 32 && data &&
                         std::find(atoms, atoms + count, move_atom) != atoms + count;
  if (data) XFree(data);
  return supported;
}

bool send_move_request(QWidget& shell, const QPoint& logical_screen_position, long direction) {
  auto* native = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
  const auto id = shell.internalWinId();
  // The offscreen platform can expose the X11 interface without a display.
  Display* display = native ? native->display() : nullptr;
  if (!display || !id) return false;
  const Window window = static_cast<Window>(id);
  XWindowAttributes attributes{};
  if (!XGetWindowAttributes(display, window, &attributes)) return false;
  const Atom move_atom = XInternAtom(display, "_NET_WM_MOVERESIZE", True);
  if (!move_atom) return false;

  int root_x{}, root_y{};
  if (direction != cancel_direction) {
    if (!supports_window_move(display, attributes.root, move_atom)) return false;
    // Qt's XCB system move/resize uses the top-level window's cached pointer
    // position, which is stale when a native child received the title press.
    // Scale only the window-local offset; X11 supplies the native root origin.
    const QPoint local = shell.mapFromGlobal(logical_screen_position);
    const qreal scale = shell.devicePixelRatioF();
    Window child{};
    if (!XTranslateCoordinates(display, window, attributes.root,
                               qRound(local.x() * scale), qRound(local.y() * scale),
                               &root_x, &root_y, &child))
      return false;
  }

  XEvent event{};
  event.xclient.type = ClientMessage;
  event.xclient.display = display;
  event.xclient.window = window;
  event.xclient.message_type = move_atom;
  event.xclient.format = 32;
  event.xclient.data.l[0] = root_x;
  event.xclient.data.l[1] = root_y;
  event.xclient.data.l[2] = direction;
  event.xclient.data.l[3] = direction != cancel_direction ? Button1 : 0;
  event.xclient.data.l[4] = 1;  // Normal application, not a window-manager tool.
  if (direction != cancel_direction) XUngrabPointer(display, CurrentTime);
  const bool sent = XSendEvent(display, attributes.root, False,
                              SubstructureRedirectMask | SubstructureNotifyMask, &event);
  XFlush(display);
  return sent;
}

}  // namespace

bool start_window_move(QWidget& shell, const QPoint& logical_screen_position) {
  if (qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
    return send_move_request(shell, logical_screen_position, move_direction);
  return shell.windowHandle() && shell.windowHandle()->startSystemMove();
}

void cancel_window_move(QWidget& shell) {
  send_move_request(shell, {}, cancel_direction);
}

bool start_window_resize(QWidget& shell, const QPoint& logical_screen_position, Qt::Edges edges) {
  if (!qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
    return shell.windowHandle() && shell.windowHandle()->startSystemResize(edges);
  // EWMH directions run clockwise from the top-left corner (0) to left (7).
  const bool left = edges.testFlag(Qt::LeftEdge), right = edges.testFlag(Qt::RightEdge);
  const bool top = edges.testFlag(Qt::TopEdge), bottom = edges.testFlag(Qt::BottomEdge);
  if ((!left && !right && !top && !bottom) || (left && right) || (top && bottom)) return false;
  const long direction = top ? (left ? 0 : right ? 2 : 1) : bottom ? (left ? 6 : right ? 4 : 5) : right ? 3 : 7;
  return send_move_request(shell, logical_screen_position, direction);
}

}  // namespace vecto::ui::linux_platform
