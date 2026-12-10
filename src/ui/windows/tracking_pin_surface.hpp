#pragma once
// Pin to Surface on the canvas (docs/features/motion-tracking.md 4.8): the artwork's context menu
// arms the shared track sampler on surfaces only (their quads are drawn; a click inside one picks
// it), or a Tracks list surface row / a Motion Tracker row with one selected surface is dropped
// or picked. The pick runs TrackingCommands::pin_to_surface for the artworks: one undo step.
// Escape or a click elsewhere cancels; nothing is modal.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/track_ref.hpp"

#include <QtCore/QString>
#include <functional>
#include <string>
#include <vector>

class QMenu;
class QWidget;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
// One surface pick: the status label ("Pin to Surface"), the picker's object name, the success
// status and the command the picked surface runs (one undo step).
struct SurfacePick final {
  std::string label;
  QString object_name;
  std::string done;
  std::function<core::ActionResult(core::EditorServices&, const core::TrackRef&)> run;
};
// Arms the shared track sampler on surfaces only for `pick`; `scope`: a widget of the window
// holding the canvas. Shared by Pin to Surface (both routes) and Follow Surface ("tag then sample").
void start_surface_pick(core::EditorServices&, QWidget* scope, SurfacePick pick, std::function<void()> changed,
                        std::function<void(QString)> failed);
// Arms the sampler for `artworks`; `scope`: a widget of the window holding the canvas.
void start_pin_to_surface(core::EditorServices&, QWidget* scope, std::vector<core::Uuid> artworks,
                          std::function<void()> changed, std::function<void(QString)> failed);
// "Pin to Surface" (a Corner Pin / Envelope submenu for vector artwork), "Follow Surface" (paths)
// and "Snap to Surface" for the selection (when the document holds surface tracks).
void add_pin_to_surface_actions(QMenu&, core::EditorServices&, QWidget* scope, std::function<void()> changed,
                                std::function<void(QString)> failed);
}  // namespace vecto::ui::windows
