#pragma once

namespace vecto::ui::windows {

// Which drag direction raises the hold-C color channel. An application
// preference (Settings › Interface), never document state.
enum class ColorKeyDirection { vertical, horizontal, diagonal };

[[nodiscard]] ColorKeyDirection color_key_direction();
// Saves the preference; false when the settings file is not writable.
bool set_color_key_direction(ColorKeyDirection direction);

}  // namespace vecto::ui::windows
