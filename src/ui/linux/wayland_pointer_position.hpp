#pragma once

#include <QtCore/QPointF>

#include <optional>

class QWindow;

namespace vecto::ui {

// Where the Wayland pointer really is, in Qt global coordinates. While a widget
// holds a mouse grab, Qt Wayland reports every motion over another surface as
// (-1, -1) on the grabbing window because it "can't know the true position".
// The seat still knows it: the focused surface and the position on that surface.
// Empty off Wayland and while the pointer is over none of this application's
// surfaces. `window` only names the Wayland connection to ask.
[[nodiscard]] std::optional<QPointF> wayland_pointer_position(const QWindow& window);

}  // namespace vecto::ui
