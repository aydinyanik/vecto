#pragma once
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"

#include <cstddef>
#include <functional>

class QMenu;

namespace vecto::ui::windows {
class DrawingThumbnails;

// Mouth Chart submenu for one Drawing Layer.
void populate_mouth_chart_menu(QMenu& menu, core::EditorServices& editor, const core::Uuid& layer,
                               DrawingThumbnails& thumbnails, const std::function<void(core::ActionResult)>& command);
// Drawing assignment, rename and removal of phoneme `index`.
void populate_phoneme_menu(QMenu& menu, core::EditorServices& editor, const core::Uuid& layer, std::size_t index,
                           DrawingThumbnails& thumbnails, const std::function<void(core::ActionResult)>& command);
// Plays the span of the selected exposures, or the exposure at the playhead, once.
core::ActionResult audition_drawing_timing(core::EditorServices& editor);
}  // namespace vecto::ui::windows
