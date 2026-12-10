#pragma once

class QListWidget;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
void attach_print_artboard_thumbnails(core::EditorServices& editor, QListWidget& list);
}
