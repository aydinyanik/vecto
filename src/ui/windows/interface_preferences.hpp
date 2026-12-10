#pragma once

#include <array>

namespace vecto::ui::windows {

inline constexpr std::array ui_scale_percentages{50, 75, 90, 100, 110, 125, 150, 175, 200};

// Initialize before QApplication so the first window uses the saved scale.
void initialize_ui_scaling();
int ui_scale_percent();
// Saves an application preference and rescales existing windows on the GUI thread.
bool set_ui_scale_percent(int percent);

}  // namespace vecto::ui::windows
