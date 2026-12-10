#pragma once

namespace vecto::ui::windows {

// Gives the renderer's Final refinement (renderer/skia_refinement_yield.hpp) a way to see that the
// user has input waiting: a mouse button or key message in the UI thread's queue, or a mouse move
// while a button is held. Reads the queue state only (GetQueueStatus): it never dispatches a message,
// so nothing re-enters Qt while a frame is being drawn. Windows only; elsewhere it installs nothing
// and refinement frames draw in one piece as before.
void install_refinement_input_probe();

}  // namespace vecto::ui::windows
