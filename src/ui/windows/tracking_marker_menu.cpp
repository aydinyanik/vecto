#include "tracking_marker_menu.hpp"
#include "attribute_tooltips.hpp"
#include "product_dialog.hpp"
#include "tracking_canvas.hpp"
#include "tracking_point_cloud.hpp"
#include "tracking_scene_canvas.hpp"
#include "tracking_solve_residuals.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <QtGui/QAction>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <vector>

namespace vecto::ui::windows {

std::optional<TrackingMarkerHit> tracking_marker_at(core::EditorServices& editor, const core::CanvasProjection& projection, QPointF view) {
  // A scene pick or Point / Surface mode owns the plate's clicks.
  if (editor.tracking.scene_pick().kind != core::TrackingCommands::ScenePickKind::none || editor.tracking.armed_footage()) return std::nullopt;
  const auto markers = tracking_canvas_markers(editor, false);
  if (!markers || markers->views->empty()) return std::nullopt;
  const auto hit = hit_tracking_marker_ring(*markers, projection, {view.x(), view.y()});
  if (!hit) return std::nullopt;
  return TrackingMarkerHit{markers->tracker, (*markers->views)[*hit].id, editor.session.document().motion_tracking.footage(markers->tracker)};
}

void populate_tracking_marker_menu(QMenu& menu, QWidget* dialogs, core::EditorServices& editor, const TrackingMarkerHit& hit,
                                   std::function<void()> changed, std::function<void(QString)> failed) {
  const auto tracker = hit.tracker;
  // The clicked track, or the selection holding it (an unselected marker is selected first, as a click selects it).
  if (!editor.tracking.track_selected(tracker, hit.track)) editor.tracking.select_tracks(tracker, {hit.track});
  const auto tracks = editor.tracking.selected_tracks(tracker);
  const auto& shown = editor.session.displayed_document();
  const auto* intent = shown.motion_tracking.find(tracker);
  const auto* point = intent ? intent->points.find(hit.track) : nullptr;
  if (!point) return;
  menu.setObjectName(QStringLiteral("tracking.marker-menu"));
  menu.setToolTipsVisible(true);
  const auto done = [changed, failed](const core::ActionResult& result) {
    if (!result.ok && !result.message.empty()) failed(QString::fromStdString(result.message));
    changed();
  };
  // The transport's and the Tracks list's own labels and help (their object names).
  const auto add = [&](const char* name, const QString& label, std::function<core::ActionResult()> run) {
    auto* action = menu.addAction(label);
    action->setObjectName(QString::fromLatin1(name));
    action->setToolTip(attribute_tooltip(action->objectName()));
    QObject::connect(action, &QAction::triggered, &menu, [run = std::move(run), done] { done(run()); });
    return action;
  };
  auto& tracking = editor.tracking;
  add("tracking.reverse-range", QStringLiteral("Track Backward"), [&tracking, tracker] { return tracking.start(tracker, -1); });
  add("tracking.range", QStringLiteral("Track Forward"), [&tracking, tracker] { return tracking.start(tracker, 1); });
  // As the Tracks list does: a track without a problem frame says so in the tracker's status, not as an error.
  add("tracking.list.problem", QStringLiteral("Go to Problem"), [&tracking, tracker, track = hit.track] {
    if (const auto result = tracking.go_to_problem(tracker, track); !result.ok) tracking.status(result.message);
    return core::ActionResult{true, {}};
  });
  menu.addSeparator();
  // Enabled and Lock as the clicked track shows them (Enabled sampled at the playhead).
  const bool enabled = point->enabled, locked = point->locked;
  add(enabled ? "tracking.list.disable" : "tracking.list.enable", enabled ? QStringLiteral("Disable") : QStringLiteral("Enable"),
      [&tracking, tracker, tracks, enabled] { return tracking.set_enabled(tracker, tracks, !enabled); });
  add(locked ? "tracking.list.unlock" : "tracking.list.lock", locked ? QStringLiteral("Unlock") : QStringLiteral("Lock"),
      [&tracking, tracker, tracks, locked] { return tracking.set_locked(tracker, tracks, !locked); });
  // An accepted solve: the Observation submenu on the shown solved frame, and the track's Landmark submenu.
  if (const auto markers = intent->solve ? tracking_canvas_markers(editor, false) : std::nullopt; markers && markers->tracker == tracker) {
    if (const auto* camera = tracking_displayed_camera(editor, *markers))
      add_tracking_repair_menu(menu, editor, TrackingRepairHit{tracker, hit.track, hit.footage, camera->pts}, changed, failed);
    const auto* record = core::solved_track(*intent->solve, hit.track);
    if (editor.tracking.show_point_cloud && core::camera_solve_published(intent->solve->outcome) && record &&
        (record->state == core::SolvedTrackState::landmark || record->state == core::SolvedTrackState::direction))
      add_scene_landmark_menu(menu, editor, SceneLandmarkHit{tracker, hit.track, hit.footage}, changed, failed);
  }
  menu.addSeparator();
  add("tracking.marker.show-in-list", QStringLiteral("Show in Tracks List"), [&editor, tracker] {
    // The tracker's Tracker tab lists its tracks with the selection revealed (the track selection is kept).
    return editor.session.set_selection({tracker}, tracker);
  });
  QWidget* parent = dialogs;
  add("tracking.list.rename", QStringLiteral("Rename…"), [&tracking, parent, tracker, tracks, name = point->name] {
    const auto typed = tracks.size() == 1
        ? prompt_text(parent, QStringLiteral("Rename Track"), QStringLiteral("Name"), QString::fromStdString(name), QStringLiteral("Rename"),
                      QStringLiteral("tracking.rename"))
        : prompt_text(parent, QStringLiteral("Rename Tracks"),
                      QStringLiteral("Base name — the %1 tracks become “Name 1” to “Name %1”").arg(tracks.size()), QStringLiteral("Point"),
                      QStringLiteral("Rename"), QStringLiteral("tracking.rename"));
    if (!typed || typed->trimmed().isEmpty()) return core::ActionResult{true, {}};
    return tracking.rename(tracker, tracks, typed->trimmed().toStdString());
  });
  add("tracking.list.delete", QStringLiteral("Delete"), [&tracking, tracker, tracks] { return tracking.erase(tracker, tracks); });
}

} // namespace vecto::ui::windows
