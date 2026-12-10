#pragma once
// The per-marker canvas context menu (WRAP-A #20; motion-tracking.md 4.3): a right-click on a track marker of the
// shown tracker (within its drawn ring) opens that track's existing actions, with the labels of the
// transport and the Tracks list, for the clicked track, or for the whole track selection when the clicked track is
// part of it. A right-click on an unselected marker first selects its track, as a click does, so every action
// (Track Forward and Backward run on the selection) applies to what the canvas shows selected. Artwork over the
// marker claims the click (the canvas's ordinary menu, as for landmarks). Only a right-click within the marker's ring
// (hit_tracking_marker_ring) opens it; anywhere else keeps the ordinary canvas menu, which the marker menu also
// ends with as its Canvas submenu (WRAP-A fix #20; product_canvas_path_interaction.cpp). Go to Problem reports a track
// without a problem frame in the tracker's status, as the Tracks list does.
//   Track Backward, Track Forward, Go to Problem; Enable or Disable, Lock or Unlock; with an accepted solve the
//   Observation submenu (Disable Observation, Disable Bad Run, Disable to Track End on the shown solved frame) and
//   the Landmark submenu of a track with a landmark; Show in Tracks List (selects the tracker, so the Tracker tab
//   lists the selected tracks); Rename…; Delete.
// The menu shows no keys: the Tracks list's keys (F2, Space, Delete, G) and the Solve Errors dialog's (D, B,
// Shift+D) act in those views only.
#include "vecto/core/document_value_types.hpp"
#include <QtCore/QPointF>
#include <QtCore/QString>
#include <functional>
#include <optional>

class QMenu;
class QWidget;
namespace vecto::core { struct EditorServices; struct CanvasProjection; }
namespace vecto::ui::windows {
struct TrackingMarkerHit final { core::Uuid tracker, track, footage; };
// The marker under `view` of the shown tracker (the selected tracker, or the tracker of the selected footage),
// outside a scene pick and a running placement; none elsewhere.
[[nodiscard]] std::optional<TrackingMarkerHit> tracking_marker_at(core::EditorServices&, const core::CanvasProjection&, QPointF view);
// Selects the clicked track unless it is part of the track selection, then fills `menu` with the track's actions.
// `dialogs` parents the Rename prompt.
void populate_tracking_marker_menu(QMenu& menu, QWidget* dialogs, core::EditorServices&, const TrackingMarkerHit&,
                                   std::function<void()> changed, std::function<void(QString)> failed);
} // namespace vecto::ui::windows
