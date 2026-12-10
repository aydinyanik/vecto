#include "track_constraint_controls.hpp"

#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <QtCore/QPointer>
#include <memory>

namespace vecto::ui::windows {
namespace {
// Window-owned canvas access, found from any sampler inside the window.
class TrackCanvasHolder final : public QObject {
 public:
  explicit TrackCanvasHolder(QWidget* parent) : QObject(parent) {}
  TrackReferenceCanvas canvas;
};
const TrackReferenceCanvas* canvas_of(const QWidget* field) {
  for (auto* scope = field; scope; scope = scope->parentWidget())
    for (auto* child : scope->children())
      if (auto* holder = dynamic_cast<TrackCanvasHolder*>(child)) return &holder->canvas;
  return nullptr;
}
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
// The tracker a dropped or picked Object Manager row names: a Motion Tracker, or a video with one.
std::optional<core::TrackRef> tracker_row(const core::Document& document, const std::optional<core::Uuid>& id) {
  if (!id) return std::nullopt;
  if (document.motion_tracking.find(*id)) return core::TrackRef{*id, {}};
  if (const auto* tracker = document.motion_tracking.for_footage(*id)) return core::TrackRef{tracker->owner, {}};
  return std::nullopt;
}
struct PickerState final {
  QPointer<TrackReferencePicker> picker;
  std::function<void()> refresh;  // captured while armed: it outlives the picker's window lookup
};
}  // namespace

void set_track_reference_canvas(QWidget* scope, TrackReferenceCanvas canvas) {
  for (auto* child : scope->children())
    if (auto* holder = dynamic_cast<TrackCanvasHolder*>(child)) { holder->canvas = std::move(canvas); return; }
  (new TrackCanvasHolder(scope))->canvas = std::move(canvas);
}

QString track_reference_text(const core::Document& document, const core::TrackRef& reference) {
  const auto* tracker = document.motion_tracking.find(reference.tracker);
  if (!tracker) return QStringLiteral("Missing Motion Tracker");
  const auto name = text(document.name_of(reference.tracker));
  if (reference.track.empty()) return name + QStringLiteral(" › Pick a track");
  const auto* point = tracker->points.find(reference.track);
  return point ? name + QStringLiteral(" › ") + QString::fromStdString(point->name)
               : name + QStringLiteral(" › ⚠ Track deleted");
}

std::optional<core::TrackRef> track_reference_from_mime(const core::Document& document, const QMimeData* mime) {
  // A Tracks list row: one track of a tracker.
  if (const auto row = owner_tag_from_mime(mime); row && row->kind == QStringLiteral("track"))
    for (const auto& tracker : document.motion_tracking.all())
      if (tracker.points.find(row->id)) return core::TrackRef{tracker.owner, row->id};
  return tracker_row(document, object_reference_from_mime(mime));
}

TrackReferencePicker* make_track_picker(core::EditorServices& editor, QWidget* parent,
                                        std::function<void(std::optional<TrackPick>)> assign, QWidget* scope,
                                        std::function<void(bool)> picking) {
  auto state = std::make_shared<PickerState>();
  const auto canvas = [state, scope]() -> const TrackReferenceCanvas* {
    if (scope) return canvas_of(scope);
    return state->picker ? canvas_of(state->picker) : nullptr;
  };
  auto* picker = new TrackReferencePicker(
      {[&editor, assign, state](std::optional<core::TrackRef> reference) {
         if (!reference) return assign(std::nullopt);
         if (reference->track.empty()) {
           // A tracker row: its selected tracks; none selected keeps sampling that tracker's markers.
           auto tracks = editor.tracking.selected_tracks(reference->tracker);
           if (!tracks.empty()) return assign(TrackPick{reference->tracker, std::move(tracks)});
           const auto name = editor.session.displayed_document().name_of(reference->tracker);
           if (editor.tracking.surface_sampling()) editor.tracking.set_surface_sampling(true, reference->tracker);
           else editor.tracking.set_sampling(true, reference->tracker);
           if (state->picker) state->picker->arm();
           if (state->refresh) state->refresh();
           editor.tracking.status("Click a track of " + std::string(name));
           return;
         }
         assign(TrackPick{reference->tracker, {reference->track}});
       },
       [&editor](const core::TrackRef& reference) { return track_reference_text(editor.session.displayed_document(), reference); },
       [canvas](QPoint global) -> std::optional<core::TrackRef> {
         const auto* found = canvas();
         return found && found->pick ? found->pick(global) : std::nullopt;
       },
       [&editor](const QMimeData* mime) { return track_reference_from_mime(editor.session.displayed_document(), mime); },
       [&editor](const QModelIndex& row) -> std::optional<core::TrackRef> {
         if (!row.isValid()) return std::nullopt;
         const auto id = row.data(Qt::UserRole).toString().toStdString();
         if (!core::is_uuid_v7(id)) return std::nullopt;
         return tracker_row(editor.session.displayed_document(), core::Uuid{id});
       }},
      parent);
  state->picker = picker;
  picker->setPickingChanged([&editor, state, canvas, picking](bool on) {
    if (on) {
      if (!editor.tracking.sampling()) editor.tracking.set_sampling(true);
      if (const auto* found = canvas()) state->refresh = found->refresh;
    } else {
      editor.tracking.set_sampling(false);
    }
    if (state->refresh) state->refresh();
    if (picking) picking(on);
  });
  picker->setLabels(QStringLiteral("Track"), QStringLiteral("Pick a track"),
                    QStringLiteral("Click a tracking marker on the canvas, drop a Tracks list row, or pick or drop a Motion "
                                   "Tracker in the Object Manager to use its selected tracks"),
                    QStringLiteral("Clear the track"));
  return picker;
}

TrackReferencePicker* make_track_target_picker(core::EditorServices& editor, core::Uuid entry, QWidget* parent,
                                               std::function<void(const core::ActionResult&)> done) {
  auto* picker = make_track_picker(editor, parent, [&editor, entry, done](std::optional<TrackPick> pick) {
    const auto tags = editor.constraints.selected_tags();
    if (tags.size() != 1) return;
    if (!pick) return done(editor.constraints.set_target(tags.front(), entry, {}));
    done(editor.tracking.add_track_targets(tags.front(), entry, pick->tracker, pick->tracks));
  });
  picker->setObjectName(QStringLiteral("constraint_tag.track.target"));
  return picker;
}

void refresh_track_target_picker(TrackReferencePicker& picker, const core::Document& document, const core::ConstraintTarget& target) {
  if (target.object.empty() || !document.contains_node(target.object)) {
    picker.setReference(std::nullopt);
    return;
  }
  picker.setReference(core::TrackRef{target.object, target.track ? target.track->track : core::Uuid{}});
}
}  // namespace vecto::ui::windows
