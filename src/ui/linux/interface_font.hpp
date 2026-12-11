#pragma once

namespace vecto::ui::windows {

// The interface is designed for Segoe UI, which few Linux computers have. When it is missing,
// Selawik (assets/app/fonts/selawik), an open font drawn to the same widths, replaces it.
// Call once, after the application object exists and before the first widget.
void install_interface_font();

}  // namespace vecto::ui::windows
