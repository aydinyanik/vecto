#pragma once
#include "vecto/core/editor_types.hpp"
#include "product_dialog.hpp"
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>

namespace vecto::ui::windows {

bool can_create_character_selection(const core::EditorServices& editor);

QAction* add_character_selection_creation(QMenu& menu, core::EditorServices& editor,
    std::function<void()> committed, std::function<void(QString)> failed);

void append_character_selection_context_menu(QMenu& menu, core::EditorServices& editor,
    std::function<void()> committed, std::function<void(QString)> failed);

QWidget* make_character_selection_control(core::EditorServices& editor,
    std::function<void()> committed, std::function<void(QString)> failed, QWidget* parent);

} // namespace vecto::ui::windows
