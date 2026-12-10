#pragma once
#include <QtCore/QString>
#include "vecto/core/editor_types.hpp"
class QWidget;
namespace vecto::core { class Editor; struct EditorServices; }
namespace vecto::ui::windows {
// Modal worker preparation; returns only after an atomic, undoable import.
bool import_svg_dialog(core::EditorServices&, QWidget*, QString file, bool new_artboard = false,
                       core::CreationMode mode = core::CreationMode::normal,
                       QString resource_directory = {}, QString name = {});
}
