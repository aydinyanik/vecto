#pragma once
// Apply Clip (docs/plans/animation-layers-and-clips.md sections 6 and 10.4): the object menu's
// Apply Clip submenu. Each clip opens the Retarget window with the selected character as the target.
#include <QtCore/QString>

#include <functional>

class QMenu;

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {

// One entry per clip source; it opens the Retarget window, whose Apply places the clip at the playhead.
void add_apply_clip_menu(QMenu& menu, core::EditorServices& editor, std::function<void()> changed,
                         std::function<void(QString)> failed);

}  // namespace vecto::ui::windows
