#include "desktop_snapshot.hpp"

#include <QtGui/QGuiApplication>
#include <QtGui/QPixmap>
#include <QtGui/QScreen>
#include <QtGui/qguiapplication_platform.h>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

int ignore_x_error(Display*, XErrorEvent*) { return 0; }

// Reads one window drawable. QScreen::grabWindow reads through the root window,
// which a rootless server rejects; a top-level window itself stays readable.
QImage read_window(WId id) {
  auto* native = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
  auto* display = native ? native->display() : nullptr;
  if (!display || !id) return {};
  const auto window = static_cast<Window>(id);
  const auto previous = XSetErrorHandler(ignore_x_error);
  QImage image;
  XWindowAttributes attributes{};
  if (XGetWindowAttributes(display, window, &attributes) && attributes.map_state == IsViewable) {
    if (auto* pixels = XGetImage(display, window, 0, 0, attributes.width, attributes.height, AllPlanes, ZPixmap)) {
      if (pixels->bits_per_pixel == 32)
        image = QImage(reinterpret_cast<const uchar*>(pixels->data), pixels->width, pixels->height,
                       pixels->bytes_per_line, QImage::Format_RGB32).copy();
      XDestroyImage(pixels);
    }
  }
  XSync(display, False);
  XSetErrorHandler(previous);
  return image;
}

}  // namespace

bool DesktopSnapshot::root_readable() {
  // Native Wayland has no readable root; XWayland's rootless server rejects GetImage.
  static const bool readable = [] {
    auto* native = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    if (!native || !native->display()) return false;
    int opcode{}, event{}, error{};
    return !XQueryExtension(native->display(), "XWAYLAND", &opcode, &event, &error);
  }();
  return readable;
}

bool DesktopSnapshot::capture(const QWidget* ignored) {
  areas_.clear();
  if (root_readable()) {
    for (auto* screen : QGuiApplication::screens()) {
      auto image = screen->grabWindow(0).toImage();
      if (image.isNull()) { areas_.clear(); return false; }
      areas_.push_back({screen->geometry(), std::move(image)});
    }
    return !areas_.empty();
  }
  // The active (main) window first, so floating tool windows stack above it.
  auto windows = QApplication::topLevelWidgets();
  std::stable_partition(windows.begin(), windows.end(), [](const QWidget* window) {
    return window == QApplication::activeWindow();
  });
  auto* native = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
  const bool x11 = native && native->display();
  for (auto* window : windows) {
    if (window == ignored || !window->isVisible() || window->isMinimized() ||
        window->windowType() == Qt::ToolTip || !window->internalWinId()) continue;
    // QWidget renders its own backing store on native Wayland. GPU canvases are
    // sampled separately by the registered canvas source, before these UI pixels.
    auto image = x11 ? read_window(window->internalWinId()) : window->grab().toImage();
    if (!image.isNull())
      areas_.push_back({QRect(window->mapToGlobal(QPoint{}), window->size()), std::move(image)});
  }
  return true;  // Pixels outside these windows are unavailable, not a failure.
}

std::optional<QColor> DesktopSnapshot::pixel(QPoint logical) const {
  for (auto area = areas_.rbegin(); area != areas_.rend(); ++area) {
    if (!area->bounds.contains(logical)) continue;
    const double sx = double(area->image.width()) / area->bounds.width();
    const double sy = double(area->image.height()) / area->bounds.height();
    const int x = std::clamp(qRound((logical.x() - area->bounds.x()) * sx), 0, area->image.width() - 1);
    const int y = std::clamp(qRound((logical.y() - area->bounds.y()) * sy), 0, area->image.height() - 1);
    return area->image.pixelColor(x, y);
  }
  return std::nullopt;
}

}  // namespace vecto::ui::windows
