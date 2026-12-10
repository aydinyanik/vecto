#pragma once

#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

// Open-source licenses page of the About dialog: a searchable component list
// beside the selected component's full license text. Reads the bundled
// licenses/third-party.json manifest and texts from Qt resources.
[[nodiscard]] QWidget* create_about_licenses(QWidget* parent);

}  // namespace vecto::ui::windows
