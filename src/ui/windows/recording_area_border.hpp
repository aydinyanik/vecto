#pragma once
#include "vecto/application/recording.hpp"
#include <QtGui/QGuiApplication>
#include <QtGui/QPainter>
#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtWidgets/QWidget>
#include "ui_theme_colors.hpp"

namespace vecto::ui::windows {
// Like the canvas Auto Key ring, this is a masked, input-transparent tool window.
// It has no canvas host: an external native application owns the recording area.
class RecordingAreaBorder final : public QWidget {
 public:
  RecordingAreaBorder() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
      Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint) {
    setObjectName("recordingAreaBorder"); setAccessibleName("Recording area boundary");
    setAttribute(Qt::WA_TranslucentBackground); setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents); setFocusPolicy(Qt::NoFocus);
  }
  static QRect logical_area(application::CaptureArea area, QScreen* screen) {
    const auto ratio = screen->devicePixelRatio();
    return {qRound(area.x / ratio), qRound(area.y / ratio), qRound(area.width / ratio), qRound(area.height / ratio)};
  }
  void sync(application::CaptureArea area, QScreen* screen, bool visible) {
    if (!visible || area.width <= 0 || area.height <= 0) { hide(); return; }
    sync_logical(logical_area(area, screen), visible);
  }
  void sync_logical(QRect area, bool visible) {
    if (!visible || area.isEmpty()) { hide(); return; }
    if (QGuiApplication::platformName().startsWith("wayland")) {
      auto* output = QGuiApplication::screenAt(area.center());
      if (!output || !output->geometry().contains(area)) { hide(); return; }
      // xdg_toplevel cannot place an arbitrary desktop rectangle. A transparent
      // fullscreen surface has a compositor-defined origin; paint the selected
      // rectangle within it and keep the entire surface input-transparent.
      (void)winId();
      windowHandle()->setScreen(output);
      perimeter_ = QRectF(area.translated(-output->geometry().topLeft())).adjusted(-1.5, -1.5, 1.5, 1.5);
      // No widget mask here: on Wayland it only clips Qt's painting, not what the
      // compositor shows, so old border positions outside the new mask stayed on
      // screen as trails. The whole surface is repainted transparent instead.
      clearMask();
      if (!isFullScreen() || !isVisible()) showFullScreen();
      update();
      return;
    }
    const auto bounds = area.adjusted(-3, -3, 3, 3);
    if (geometry() != bounds) {
      setGeometry(bounds);
      setMask(QRegion(rect()) - QRegion(rect().adjusted(3, 3, -3, -3)));
    }
    perimeter_ = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    if (!isVisible()) show();
  }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect(), Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    QPen pen(theme_color("#202020"), 3); pen.setJoinStyle(Qt::MiterJoin);
    painter.setPen(pen); painter.setBrush(Qt::NoBrush);
    painter.drawRect(perimeter_);
    pen.setColor(theme_color("#ffb052")); pen.setDashPattern({4, 4}); painter.setPen(pen); painter.drawRect(perimeter_);
  }
 private:
  QRectF perimeter_;
};
} // namespace vecto::ui::windows
