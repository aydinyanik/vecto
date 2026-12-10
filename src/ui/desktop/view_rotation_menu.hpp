#pragma once

#include <functional>

class QMenu;

namespace vecto::ui::windows {
class ProductCanvas;
}

namespace vecto_desktop {

// View menu commands that turn and mirror the 2D canvas view (navigation only;
// docs/workflows/application-ui.md, "Canvas transforms and widgets"). `typing`
// suppresses the single-key defaults while a text field owns the keyboard.
void add_view_rotation_actions(QMenu& view, vecto::ui::windows::ProductCanvas& canvas,
                               std::function<bool()> typing);

}  // namespace vecto_desktop
