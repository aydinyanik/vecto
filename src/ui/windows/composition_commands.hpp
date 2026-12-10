#pragma once
#include "vecto/core/editor_types.hpp"
#include "product_dialog.hpp"
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QApplication>
namespace vecto::ui::windows {
void place_artboard_dialog(core::EditorServices& editor, QWidget* parent, core::CreationMode mode,
    const std::function<void()>& changed, const std::function<void(QString)>& failed);
void extract_artboard_dialog(core::EditorServices& editor, QWidget* parent,
    const std::function<void()>& changed, const std::function<void(QString)>& failed);
// Place Artboard and, for a selected composition, Open Artboard and Make Unique.
void add_composition_commands(QMenu& menu, core::EditorServices& editor,
    std::function<void()> changed, std::function<void(QString)> failed,
    std::function<void(const core::Uuid&)> frame_source = {});
} // namespace vecto::ui::windows
