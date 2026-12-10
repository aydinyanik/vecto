#include "screen_color_sampling.hpp"
#include "../tablet_input.hpp"

#include <QtWidgets/QWidget>
#ifndef _WIN32
#include "../linux/desktop_snapshot.hpp"
#endif

#ifndef _WIN32
namespace vecto::ui::windows {

// A readable X11 root is sampled live; under XWayland a snapshot of Vecto's own windows serves the gesture.
struct ScreenCapture final { DesktopSnapshot snapshot; };

ScreenWindowHandle screen_window_handle(WId id) { return id; }

ScreenCaptureHandle acquire_screen_capture() {
  auto* capture = new ScreenCapture;
  if (!DesktopSnapshot::root_readable()) capture->snapshot.capture();
  return capture;
}

void release_screen_capture(ScreenCaptureHandle capture) { delete capture; }

bool screen_cursor_position(ScreenPoint* point) {
  const auto cursor = vecto::ui::TabletInput::cursor_position(); *point = {cursor.x(), cursor.y()}; return true;
}

}  // namespace vecto::ui::windows
#endif

namespace vecto::ui::windows {

std::vector<CanvasColorSource>& canvas_color_sources() {
  static std::vector<CanvasColorSource> sources;
  return sources;
}

void unregister_canvas_color_source(const void* owner) {
  std::erase_if(canvas_color_sources(), [owner](const auto& source) { return source.owner == owner; });
}

void register_canvas_color_source(CanvasColorSource source) {
  static std::uint64_t next_identity{};
  unregister_canvas_color_source(source.owner);
  source.identity = ++next_identity;
  canvas_color_sources().push_back(std::move(source));
}

}  // namespace vecto::ui::windows

#ifndef _WIN32
namespace vecto::ui::windows {

CanvasColorSample sample_canvas_color(ScreenPoint point, WId ignored_overlay) {
  const QPoint global(point.x, point.y);
  auto* hit = QApplication::widgetAt(global);
  for (const auto& source : canvas_color_sources()) {
    auto* canvas = QWidget::find(source.window);
    if (!canvas || !canvas->isVisible()) continue;
    const auto local = canvas->mapFromGlobal(global);
    if (!canvas->rect().contains(local)) continue;
    auto* overlay = ignored_overlay ? QWidget::find(ignored_overlay) : nullptr;
    if (hit && hit != overlay && !(overlay && overlay->isAncestorOf(hit)) &&
        hit != canvas && !canvas->isAncestorOf(hit)) continue;
    const auto ratio = canvas->devicePixelRatioF();
    return {true, std::nullopt, source.identity,
        {static_cast<int>(local.x() * ratio), static_cast<int>(local.y() * ratio)},
        source.revision ? source.revision() : 0};
  }
  return {};
}

CanvasColorSample sample_screen_color(ScreenCaptureHandle capture, ScreenPoint point,
                                              WId ignored_overlay) {
  const auto canvas = sample_canvas_color(point, ignored_overlay);
  if (canvas.claimed) return canvas;
  if (!DesktopSnapshot::root_readable()) {
    const auto pixel = capture ? capture->snapshot.pixel(QPoint(point.x, point.y)) : std::nullopt;
    if (!pixel) return {};
    return {false, core::Color{pixel->red(), pixel->green(), pixel->blue(), 255}};
  }
  auto* screen = QGuiApplication::screenAt(QPoint(point.x, point.y));
  if (!screen) return {};
  const auto origin = screen->geometry().topLeft();
  const auto image = screen->grabWindow(0, point.x - origin.x(), point.y - origin.y(), 1, 1).toImage();
  if (image.isNull()) return {};
  const auto pixel = image.pixelColor(0, 0);
  return {false, core::Color{pixel.red(), pixel.green(), pixel.blue(), 255}};
}

}  // namespace vecto::ui::windows
#endif
