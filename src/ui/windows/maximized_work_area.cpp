#include "maximized_work_area.hpp"

#include <QtWidgets/QWidget>

#ifdef _WIN32
#include <QtCore/QAbstractNativeEventFilter>
#include <QtCore/QCoreApplication>
#include <QtCore/QObject>
#include <QtCore/QPointer>

#include <windows.h>
#include <shellapi.h>
#endif

namespace vecto::ui::windows {

#ifdef _WIN32
namespace {

bool same_rect(const RECT& a, const RECT& b) {
  return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

// Leaves the edge pixel free wherever an auto-hide taskbar sits on this
// monitor, so the pointer can still reach and reveal it.
RECT clear_of_auto_hide_taskbars(const MONITORINFO& monitor) {
  RECT area = monitor.rcWork;
  constexpr UINT edges[] = {ABE_LEFT, ABE_TOP, ABE_RIGHT, ABE_BOTTOM};
  for (const UINT edge : edges) {
    APPBARDATA data{};
    data.cbSize = sizeof(data);
    data.uEdge = edge;
    data.rc = monitor.rcMonitor;
    if (!reinterpret_cast<HWND>(SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &data)))
      continue;
    // Only a taskbar touching the work area's edge can be covered.
    if (edge == ABE_LEFT && area.left == monitor.rcMonitor.left) area.left += 1;
    if (edge == ABE_TOP && area.top == monitor.rcMonitor.top) area.top += 1;
    if (edge == ABE_RIGHT && area.right == monitor.rcMonitor.right) area.right -= 1;
    if (edge == ABE_BOTTOM && area.bottom == monitor.rcMonitor.bottom) area.bottom -= 1;
  }
  return area;
}

class MaximizedWorkArea final : public QObject, public QAbstractNativeEventFilter {
 public:
  explicit MaximizedWorkArea(QWidget& shell) : QObject(&shell), shell_(&shell) {
    QCoreApplication::instance()->installNativeEventFilter(this);
  }

  ~MaximizedWorkArea() override {
    if (auto* application = QCoreApplication::instance())
      application->removeNativeEventFilter(this);
  }

  bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override {
    const auto* msg = static_cast<const MSG*>(message);
    if (msg->message != WM_WINDOWPOSCHANGING || !shell_ ||
        msg->hwnd != reinterpret_cast<HWND>(shell_->internalWinId()))
      return false;
    auto* position = reinterpret_cast<WINDOWPOS*>(msg->lParam);
    if (position->flags & (SWP_NOSIZE | SWP_NOMOVE)) return false;
    // QWidget records the requested state before Qt moves the window.
    const Qt::WindowStates state = shell_->windowState();
    const bool maximized = state.testFlag(Qt::WindowMaximized) &&
                           !state.testFlag(Qt::WindowFullScreen);
    if (!maximized && !IsZoomed(msg->hwnd)) return false;
    const RECT proposed{position->x, position->y,
                        position->x + position->cx, position->y + position->cy};
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromRect(&proposed, MONITOR_DEFAULTTONEAREST), &monitor) ||
        !same_rect(proposed, monitor.rcWork))
      return false;
    const RECT area = clear_of_auto_hide_taskbars(monitor);
    position->x = area.left;
    position->y = area.top;
    position->cx = area.right - area.left;
    position->cy = area.bottom - area.top;
    return false;
  }

 private:
  QPointer<QWidget> shell_;
};

}  // namespace

void keep_maximized_clear_of_auto_hide_taskbar(QWidget& shell) {
  new MaximizedWorkArea(shell);
}

#else

void keep_maximized_clear_of_auto_hide_taskbar(QWidget&) {}

#endif

}  // namespace vecto::ui::windows
