#pragma once

#include "../field_menu_command.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include <QtWidgets/QMenu>

namespace vecto::ui::windows {

void append_path_point_binding_action(QMenu& menu, QWidget* canvas, core::EditorServices& editor,
    std::function<void()> changed, std::function<void(QString)> failed);

void append_path_point_animation_menu(QMenu& menu, QWidget* canvas, bool enabled,
    std::function<core::ActionResult()> set_key, std::function<void()> changed,
    std::function<void(QString)> failed);

}  // namespace vecto::ui::windows
