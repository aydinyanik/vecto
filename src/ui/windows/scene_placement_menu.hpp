#pragma once
// Placement in the solved scene from the artwork's context menu (TRACK-003 T3b; spec 4.9 steps
// 9-11): Place at Scene Origin, Place on Landmark… and Place on Ground… for the selected artwork
// when its artboard holds a solved Motion Tracker (TrackingCommands::scene_tracker). The pick items
// start a canvas pick (tracking_scene_canvas.hpp); unusable solves keep the items with the reason.
#include <QtCore/QString>
#include <functional>

class QMenu;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
void add_scene_placement_actions(QMenu&, core::EditorServices&, std::function<void()> changed, std::function<void(QString)> failed);
} // namespace vecto::ui::windows
