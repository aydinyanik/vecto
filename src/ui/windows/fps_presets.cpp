#include "fps_presets.hpp"

namespace vecto::ui::windows {

void populate_fps_presets(QComboBox& combo) {
  for (const auto& preset : kFpsPresets)
    combo.addItem(QString::fromUtf8(preset.label), preset.value);
  combo.addItem(QStringLiteral("Custom"));
  combo.setAccessibleName(QStringLiteral("FPS preset"));
  combo.setMaxVisibleItems(10);
}

int fps_preset_index(double fps) {
  for (int i = 0; i < static_cast<int>(kFpsPresets.size()); ++i)
    if (std::abs(kFpsPresets[i].value - fps) < 1e-7) return i;
  return static_cast<int>(kFpsPresets.size());
}

}  // namespace vecto::ui::windows
