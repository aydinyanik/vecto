#pragma once

class QWidget;

namespace vecto::ui::windows {

// Qt Wayland grabs a popup with the serial of the last click, key press or touch.
// Before the session's first such input it has none and maps a popup as a loose
// top-level window instead. This hands Qt the seat's latest serial (the pointer
// or pen entering `anchor`'s window) so a hover-opened popup anchors to it.
// Returns false when no popup can be anchored yet. Off Wayland it returns true.
bool ensure_wayland_popup_serial(const QWidget& anchor);

}  // namespace vecto::ui::windows
