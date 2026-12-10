// Scene picks on the canvas (TRACK-003 T3b; tracking_scene_canvas.hpp).
#include "tracking_scene_canvas.hpp"
#include "attribute_tooltips.hpp"
#include "canvas_label_cache.hpp"
#include "tracking_canvas.hpp"
#include "tracking_point_cloud.hpp"
#include "../../renderer/skia_scene_draw.hpp"
#include "../../renderer/skia_solve_cloud_overlay.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <QtWidgets/QMenu>

namespace vecto::ui::windows {
namespace {
using Kind = core::TrackingCommands::ScenePickKind;
using Placement = core::TrackingCommands::ScenePlacement;
// The plate point (source px) under `view`, when the click lies on the shown footage.
std::optional<core::Point> plate_point(core::EditorServices& editor, const TrackingCanvasMarkers& markers, const core::CanvasProjection& projection,
                                       core::Point view) {
  const auto& document = editor.session.displayed_document();
  const auto footage = document.motion_tracking.footage(markers.tracker);
  const auto plate = core::displayed_source_plate(editor.frame.scene(), footage);
  const auto source = plate ? tracking_view_to_source(document, footage, plate->domain, projection, view,
                                                      editor.node_graphs.graph_evaluation().writes) : std::nullopt;
  if (!source || source->x < 0 || source->y < 0 || source->x >= markers.source.x || source->y >= markers.source.y) return std::nullopt;
  return source;
}
// Placeable artwork of the selection (not the footage, a tracker or a camera).
std::vector<core::Uuid> placeable_selection(core::EditorServices& editor) {
  const auto& document = editor.session.document();
  std::vector<core::Uuid> objects;
  for (const auto& id : editor.session.selection().ordered)
    if (!document.motion_tracking.find(id) && !document.motion_tracking.for_footage(id) && !core::camera_of(document, id) &&
        document.transform_of(id) && !document.find_artboard(id))
      objects.push_back(id);
  return objects;
}
} // namespace

bool scene_pick_press(core::EditorServices& editor, const core::CanvasProjection& projection, core::Point view) {
  const auto& pick = editor.tracking.scene_pick();
  if (pick.kind == Kind::none) return false;
  const auto markers = tracking_canvas_markers(editor, false);
  const auto source = markers ? plate_point(editor, *markers, projection, view) : std::nullopt;
  if (!source) {
    // Beside the plate: the pick ends and the click keeps its ordinary meaning.
    editor.tracking.cancel_scene_pick();
    editor.tracking.status("Scene pick cancelled (clicked beside the footage)");
    return false;
  }
  if (pick.kind == Kind::place_ground) { (void)editor.tracking.pick_scene_point(*source); return true; }
  const auto track = pick_point_cloud(editor, *markers, projection, view, 8);
  if (!track) {
    editor.tracking.status(editor.tracking.scene_pick_prompt() + " (no landmark under the pointer: click a ring of the point cloud)");
    return true;
  }
  (void)editor.tracking.pick_scene_landmark(*track);
  return true;
}

void append_scene_pick_label(core::EditorServices& editor, const core::CanvasProjection& projection, double device_scale, QSize view_size,
                             renderer::CanvasOverlay& overlay) {
  const auto& pick = editor.tracking.scene_pick();
  if (pick.kind == Kind::none) return;
  thread_local CanvasLabelCache labels;
  const auto text = QString::fromStdString(editor.tracking.scene_pick_prompt());
  const auto image = labels.image(text, device_scale);
  // Top centre of the visible canvas (the label's own width, in logical px, centres it).
  const double width = image ? double(image->width()) / device_scale : 0;
  const core::Point at = projection.view_to_world({std::max(12.0, (view_size.width() - width) / 2), 12});
  overlay.labels.push_back({at, {0, 0}, image});
}

std::optional<SceneLandmarkHit> scene_landmark_at(core::EditorServices& editor, const core::CanvasProjection& projection, QPointF view_point) {
  // Only the selected tracker's (or footage's) shown cloud, within a ring's drawn radius.
  if (editor.tracking.scene_pick().kind != Kind::none) return std::nullopt;
  const auto markers = tracking_canvas_markers(editor, false);
  if (!markers || !editor.tracking.show_point_cloud) return std::nullopt;
  const core::Point view{view_point.x(), view_point.y()};
  if (!plate_point(editor, *markers, projection, view)) return std::nullopt;
  const auto track = pick_point_cloud(editor, *markers, projection, view, renderer::point_cloud_radius(1));
  const auto* intent = track ? editor.session.document().motion_tracking.find(markers->tracker) : nullptr;
  if (!intent || !intent->points.find(*track)) return std::nullopt;
  return SceneLandmarkHit{markers->tracker, *track, editor.session.document().motion_tracking.footage(markers->tracker)};
}

void add_scene_landmark_menu(QMenu& parent, core::EditorServices& editor, const SceneLandmarkHit& hit, std::function<void()> changed,
                             std::function<void(QString)> failed) {
  const auto tracker = hit.tracker;
  const auto* intent = editor.session.document().motion_tracking.find(tracker);
  const auto* point = intent ? intent->points.find(hit.track) : nullptr;
  if (!point) return;
  const bool rotation = intent->solve && intent->solve->outcome == core::CameraSolveOutcome::rotation_only;
  const auto done = [changed, failed](const core::ActionResult& result) {
    if (!result.ok && !result.message.empty()) failed(QString::fromStdString(result.message));
    changed();
  };
  parent.addSeparator();
  auto* menu = parent.addMenu(QString::fromStdString("Landmark · " + point->name));
  menu->setObjectName(QStringLiteral("tracking.scene.landmark-menu"));
  menu->setToolTipsVisible(true);
  const auto add = [&](const QString& label, const QString& name, std::function<core::ActionResult()> run, bool enabled = true) {
    auto* action = menu->addAction(label);
    action->setObjectName(name);
    action->setToolTip(attribute_tooltip(name));
    action->setEnabled(enabled);
    QObject::connect(action, &QAction::triggered, menu, [run, done] { done(run()); });
    return action;
  };
  const auto id = hit.track;
  add(QStringLiteral("Set Origin Here"), QStringLiteral("tracking.scene.menu.origin"),
      [&editor, tracker, id] { return editor.tracking.set_scene_origin(tracker, id); }, !rotation);
  add(rotation ? QStringLiteral("Set Up / Forward from Here…") : QStringLiteral("Set Ground from Here…"), QStringLiteral("tracking.scene.menu.ground"),
      [&editor, tracker, id, rotation] {
        const auto begun = editor.tracking.begin_scene_pick(tracker, rotation ? Kind::directions : Kind::ground);
        return begun.ok ? editor.tracking.pick_scene_landmark(id) : begun;
      });
  add(QStringLiteral("Known Distance from Here…"), QStringLiteral("tracking.scene.menu.distance"),
      [&editor, tracker, id] {
        const auto begun = editor.tracking.begin_scene_pick(tracker, Kind::distance);
        return begun.ok ? editor.tracking.pick_scene_landmark(id) : begun;
      }, !rotation);
  menu->addSeparator();
  add(QStringLiteral("Add Card Here"), QStringLiteral("tracking.scene.menu.card"),
      [&editor, tracker, id] { return editor.tracking.place_in_scene(tracker, {}, Placement::landmark, id); });
  // The artwork selected together with the tracker (the right-click keeps the selection).
  const auto objects = placeable_selection(editor);
  auto* place = add(objects.empty() ? QStringLiteral("Place Selected Artwork Here") : objects.size() > 1 ? QStringLiteral("Place %1 Objects Here").arg(objects.size()) :
          QStringLiteral("Place “%1” Here").arg(QString::fromStdString(std::string(editor.session.document().name_of(objects.front())))),
      QStringLiteral("tracking.scene.menu.place"),
      [&editor, tracker, id, objects] { return editor.tracking.place_in_scene(tracker, objects, Placement::landmark, id); }, !objects.empty());
  if (objects.empty())
    place->setToolTip(QStringLiteral("Select the artwork together with the Motion Tracker (Shift-click it in the Object Manager), "
                                     "or right-click the artwork and choose Place on Landmark…"));
}
} // namespace vecto::ui::windows
