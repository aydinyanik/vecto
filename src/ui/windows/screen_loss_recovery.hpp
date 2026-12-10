#pragma once

namespace vecto::ui::windows {
// Keeps top-level windows visible when every output disappears and returns (a
// monitor standby or HDMI dropout). Qt then moves windows onto a placeholder
// screen and back; each move recreates the native window hidden and leaves
// showing it again to the application.
void install_screen_loss_recovery();
}  // namespace vecto::ui::windows
