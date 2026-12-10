#pragma once
#include <QtWidgets/QComboBox>
#include <array>
#include <cmath>

namespace vecto::ui::windows {
struct FpsPreset { const char* label; double value; };
inline constexpr std::array kFpsPresets{
    FpsPreset{"6 · Stop motion", 6}, FpsPreset{"12 · Animation", 12},
    FpsPreset{"23.976", 24000.0 / 1001.0}, FpsPreset{"24 · Film", 24},
    FpsPreset{"25", 25}, FpsPreset{"29.97", 30000.0 / 1001.0},
    FpsPreset{"30", 30}, FpsPreset{"50", 50}, FpsPreset{"60", 60}};
void populate_fps_presets(QComboBox& combo);
int fps_preset_index(double fps);
} // namespace vecto::ui::windows
