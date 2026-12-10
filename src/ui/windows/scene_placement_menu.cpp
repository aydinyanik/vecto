#include "scene_placement_menu.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <QtWidgets/QMenu>

namespace vecto::ui::windows {
void add_scene_placement_actions(QMenu& menu, core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed) {
  using Kind = core::TrackingCommands::ScenePickKind;
  using Placement = core::TrackingCommands::ScenePlacement;
  const auto& document = editor.session.document();
  std::vector<core::Uuid> objects;
  for (const auto& id : editor.session.selection().ordered)
    if (!document.motion_tracking.find(id) && !document.motion_tracking.for_footage(id) && !core::camera_of(document, id) &&
        document.transform_of(id) && !document.find_artboard(id))
      objects.push_back(id);
  if (objects.empty()) return;
  const auto tracker = editor.tracking.scene_tracker(objects);
  if (tracker.empty()) return;
  const auto* intent = document.motion_tracking.find(tracker);
  const auto* solve = intent ? intent->solve.get() : nullptr;
  const auto reason = core::scene_unusable_reason(solve, false);
  const bool ground = reason.empty() && core::scene_ground_height(core::camera_scene_frame(*solve, intent->scene)).has_value();
  const QString what = objects.size() == 1 ? QStringLiteral("“%1”").arg(QString::fromStdString(std::string(document.name_of(objects.front()))))
                                           : QStringLiteral("%1 objects").arg(objects.size());
  const auto report = [changed, failed](const core::ActionResult& result) {
    if (!result.ok && !result.message.empty()) failed(QString::fromStdString(result.message));
    changed();
  };
  menu.addSeparator();
  const auto add = [&](const QString& label, const QString& name, bool enabled, const QString& disabled, std::function<void()> run) {
    auto* action = menu.addAction(label);
    action->setObjectName(name);
    action->setEnabled(enabled);
    action->setToolTip(enabled ? attribute_tooltip(name) : disabled);
    QObject::connect(action, &QAction::triggered, action, std::move(run));
  };
  const auto refused = QString::fromStdString(reason);
  add(QStringLiteral("Place at Scene Origin"), QStringLiteral("tracking.scene.place-origin"), reason.empty(), refused,
      [&editor, tracker, objects, report] { report(editor.tracking.place_in_scene(tracker, objects, Placement::origin)); });
  add(QStringLiteral("Place %1 on Landmark…").arg(what), QStringLiteral("tracking.scene.place-landmark"), reason.empty(), refused,
      [&editor, tracker, objects, report] { report(editor.tracking.begin_scene_pick(tracker, Kind::place_landmark, objects)); });
  add(QStringLiteral("Place %1 on Ground…").arg(what), QStringLiteral("tracking.scene.place-ground"), ground,
      reason.empty() ? QStringLiteral("Set Ground first (Motion Tracker › Tracker tab › Scene)") : refused,
      [&editor, tracker, objects, report] { report(editor.tracking.begin_scene_pick(tracker, Kind::place_ground, objects)); });
}
} // namespace vecto::ui::windows
