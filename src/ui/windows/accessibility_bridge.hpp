#pragma once

namespace vecto::ui::windows {

// Keeps Qt's assistive-technology bridge (screen readers and other accessibility clients)
// switched off on every platform. Call once after the QApplication exists.
void disable_accessibility_bridge();

}  // namespace vecto::ui::windows
