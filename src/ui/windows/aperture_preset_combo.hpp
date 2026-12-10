#pragma once
// The aperture preset menu shared by Lens Blur and Depth of Field: a placeholder entry, then
// each preset with its shape as an icon. Activating index n > 0 means preset n - 1.

class QComboBox;
class QString;
class QWidget;

namespace vecto::ui {

[[nodiscard]] QComboBox* make_aperture_preset_combo(QWidget* parent, const QString& object_name);

}  // namespace vecto::ui
