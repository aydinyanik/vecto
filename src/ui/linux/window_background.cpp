#include "window_background.hpp"
#include "../windows/ui_theme_colors.hpp"

#include <QtCore/QEvent>
#include <QtGui/QGuiApplication>
#include <QtGui/qguiapplication_platform.h>
#include <QtWidgets/QWidget>

#include <X11/Xlib.h>

namespace vecto::ui::linux_platform {
namespace {

class WindowBackground final : public QObject {
 public:
  WindowBackground(QWidget& shell, QRgb color) : QObject(&shell), shell_(shell), color_(color) {
    shell_.installEventFilter(this);
    apply();
  }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == &shell_ && (event->type() == QEvent::WinIdChange ||
                              event->type() == QEvent::Show))
      apply();
    return QObject::eventFilter(watched, event);
  }

 private:
  void apply() {
    // Do not force creation of a native window during widget construction.
    const auto id = shell_.internalWinId();
    if (!id) return;
    // Offscreen QPA also exposes this interface (for GLX), but its window IDs are
    // not X11 windows and its display may be null.
    if (QGuiApplication::platformName() != QLatin1String("xcb")) return;
    auto* native = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    if (!native || !native->display()) return;
    // Painting/presentation follows the native resize. Initialize newly exposed
    // pixels on the server so they cannot inherit old desktop or panel contents.
    XSetWindowBackground(native->display(), static_cast<Window>(id), color_);
    XFlush(native->display());
  }

  QWidget& shell_;
  QRgb color_;
};

}  // namespace

void install_window_background(QWidget& shell) {
  new WindowBackground(shell, windows::neutral_theme_color(QColor("#1C1F23")).rgb());
}

void install_canvas_background(QWidget& canvas) {
  new WindowBackground(canvas, QColor("#0D0D0D").rgb());
}

}  // namespace vecto::ui::linux_platform
