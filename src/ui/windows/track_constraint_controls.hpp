#pragma once
// Track constraint target rows (docs/features/motion-tracking.md 4.5, 6.2): the shared reference
// sampler typed for one track of a Motion Tracker. Arming it shows every visible tracker's
// markers on the canvas; a marker click, an Object Manager tracker (or footage) row drop or pick
// assigns tracks. A tracker row assigns its selected tracks; with none selected the sampler stays
// armed on that tracker's markers. Escape cancels; nothing is modal.
#include "object_reference_picker.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/motion_tracking.hpp"

#include <functional>
#include <optional>
#include <vector>

namespace vecto::core {
struct ConstraintTarget;
struct EditorServices;
class Document;
}  // namespace vecto::core

namespace vecto::ui::windows {
using TrackReferencePicker = TypedReferencePicker<core::TrackRef>;

// Canvas access for Track samplers inside `scope` (the main window): the track under a global
// point, and a canvas overlay refresh when sampling starts or stops.
struct TrackReferenceCanvas final {
  std::function<std::optional<core::TrackRef>(QPoint)> pick;
  std::function<void()> refresh;
};
void set_track_reference_canvas(QWidget* scope, TrackReferenceCanvas canvas);

// "Tracker › Point 3"; a track the tracker no longer holds reads "Tracker › Track deleted".
[[nodiscard]] QString track_reference_text(const core::Document&, const core::TrackRef&);
// A track sampler shared by Track constraint targets, Link to Track and Track Sample nodes: a marker
// click or a Tracks list row drop delivers that track; a picked or dropped Motion Tracker (or
// footage) row delivers its selected tracks, and without selected tracks keeps sampling it.
// `scope`: the widget whose window holds the canvas (widgets outside the window tree, such as node
// graph cards, pass their panel); the picker's own window otherwise.
struct TrackPick final {
  core::Uuid tracker;
  std::vector<core::Uuid> tracks;  // never empty
};
// `picking` (optional) observes the sampler arming and disarming after the picker's own handling.
[[nodiscard]] TrackReferencePicker* make_track_picker(core::EditorServices&, QWidget* parent,
                                                      std::function<void(std::optional<TrackPick>)> assign,
                                                      QWidget* scope = nullptr, std::function<void(bool)> picking = {});
// The track a dropped Tracks list row names, or the tracker an Object Manager row names (track empty).
[[nodiscard]] std::optional<core::TrackRef> track_reference_from_mime(const core::Document&, const QMimeData*);
// The target row's sampler for target `entry` of the selected Track tag; `done` reports each command.
[[nodiscard]] TrackReferencePicker* make_track_target_picker(core::EditorServices&, core::Uuid entry, QWidget* parent,
                                                             std::function<void(const core::ActionResult&)> done);
void refresh_track_target_picker(TrackReferencePicker&, const core::Document&, const core::ConstraintTarget&);
}  // namespace vecto::ui::windows
