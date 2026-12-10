#pragma once

#include <QtCore/QPoint>
#include <QtCore/QRect>
#include <QtGui/QColor>
#include <QtGui/QImage>

#include <optional>
#include <vector>

class QWidget;

namespace vecto::ui::windows {

// One still image of the desktop for explicit color sampling gestures, addressed
// in Qt logical screen coordinates. An ordinary X11 server serves the root window.
// Wayland and rootless XWayland cannot read other clients' windows, so the
// snapshot holds this application's own visible top-level windows instead.
class DesktopSnapshot final {
 public:
  // Only a conventional X11 server exposes directly readable desktop pixels.
  static bool root_readable();
  // Captures the desktop, or this application's windows except `ignored`.
  bool capture(const QWidget* ignored = nullptr);
  void reset() { areas_.clear(); }
  std::optional<QColor> pixel(QPoint logical) const;

 private:
  struct Area final { QRect bounds; QImage image; };
  std::vector<Area> areas_;  // Later areas are stacked above earlier ones.
};

}  // namespace vecto::ui::windows
