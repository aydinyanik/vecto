#include "tracking_pin_surface.hpp"

#include "attribute_tooltips.hpp"
#include "track_constraint_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/surface_pin.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QAction>
#include <QtWidgets/QMenu>

#include <algorithm>
#include <memory>

namespace vecto::ui::windows {
namespace {
// The one sampler armed for a Pin to Surface (a new request replaces it).
QPointer<TrackReferencePicker>& active_picker() {
  static QPointer<TrackReferencePicker> picker;
  return picker;
}
}  // namespace

void start_surface_pick(core::EditorServices& editor, QWidget* scope, SurfacePick pick_action, std::function<void()> changed,
                        std::function<void(QString)> failed) {
  if (!scope || !pick_action.run) return;
  if (auto& old = active_picker()) old->deleteLater();
  auto done = std::make_shared<bool>(false);
  const auto label = pick_action.label;
  auto* picker = make_track_picker(editor, scope->window(), [&editor, pick_action, changed, failed, done](std::optional<TrackPick> pick) {
    if (!pick) return;
    // A tracker row delivers its selected tracks: exactly one of them must be a surface.
    const auto* tracker = editor.session.document().motion_tracking.find(pick->tracker);
    std::vector<core::Uuid> surfaces;
    for (const auto& id : pick->tracks)
      if (const auto* track = tracker ? tracker->points.find(id) : nullptr; track && track->surface) surfaces.push_back(id);
    if (surfaces.size() != 1) {
      failed(surfaces.empty() ? QStringLiteral("Pick a surface track (a quad on the canvas)") : QStringLiteral("Select one surface of the Motion Tracker"));
      return;
    }
    *done = true;
    const auto result = pick_action.run(editor, {pick->tracker, surfaces.front()});
    if (!result.ok) failed(QString::fromStdString(result.message));
    else editor.tracking.status(result.message.empty() ? pick_action.done : result.message);
    changed();
  }, scope->window(), [&editor, done, label](bool on) {
    if (on) return;
    // After the pick (the sampler disarms before it delivers): only an abandoned pick reports.
    QTimer::singleShot(0, [&editor, done, label] { if (!*done) editor.tracking.status(label + " cancelled"); });
    if (auto& current = active_picker()) current->deleteLater();
  });
  picker->setObjectName(pick_action.object_name);
  picker->hide();
  active_picker() = picker;
  editor.tracking.set_surface_sampling(true);
  picker->arm();
  editor.tracking.status(label + ": click a surface");
}

void start_pin_to_surface(core::EditorServices& editor, QWidget* scope, std::vector<core::Uuid> artworks,
                          std::function<void()> changed, std::function<void(QString)> failed) {
  if (artworks.empty()) return;
  start_surface_pick(editor, scope, {"Pin to Surface", QStringLiteral("tracking.pin.surface"),
      "Pinned to the surface: Snap to Surface fits the artwork to its corners",
      [artworks](core::EditorServices& e, const core::TrackRef& surface) { return e.tracking.pin_to_surface(artworks, surface); }},
      std::move(changed), std::move(failed));
}

void add_pin_to_surface_actions(QMenu& menu, core::EditorServices& editor, QWidget* scope, std::function<void()> changed,
                                std::function<void(QString)> failed) {
  if (!editor.tracking.has_surface_tracks()) return;
  std::vector<core::Uuid> artworks, pinned, paths;
  const auto& document = editor.session.document();
  for (const auto& id : editor.session.selection().ordered) {
    if (editor.tracking.pinnable(id)) artworks.push_back(id);
    // Snap to Surface: a pinned artwork, or an Envelope a pin drives.
    if (!core::surface_pins(document, id).empty()) pinned.push_back(id);
    if (editor.tracking.followable(id)) paths.push_back(id);
  }
  const auto guarded = QPointer<QWidget>(scope);
  const auto add = [](QMenu& into, const QString& text, const QString& name) {
    auto* action = into.addAction(text);
    action->setObjectName(name);
    action->setToolTip(attribute_tooltip(name));
    return action;
  };
  if (!artworks.empty()) {
    // Vector artwork chooses its route: Corner Pin (perspective, the default) or Envelope (bilinear).
    const bool vector = editor.tracking.envelope_pinnable(artworks);
    auto* into = vector ? menu.addMenu(QStringLiteral("Pin to Surface")) : &menu;
    if (vector) {
      into->setObjectName(QStringLiteral("tracking.context.pin-surface-menu"));
      into->setToolTipsVisible(true);
    }
    auto* pin = add(*into, vector ? QStringLiteral("Corner Pin (perspective)") : QStringLiteral("Pin to Surface"),
                    QStringLiteral("tracking.context.pin-surface"));
    QObject::connect(pin, &QAction::triggered, pin, [&editor, guarded, artworks, changed, failed] {
      if (guarded) start_pin_to_surface(editor, guarded, artworks, changed, failed);
    });
    if (vector) {
      into->setDefaultAction(pin);
      auto* envelope = add(*into, QStringLiteral("Envelope (bilinear deform)"), QStringLiteral("tracking.context.pin-envelope"));
      QObject::connect(envelope, &QAction::triggered, envelope, [&editor, guarded, artworks, changed, failed] {
        if (!guarded) return;
        start_surface_pick(editor, guarded, {"Pin to Surface", QStringLiteral("tracking.pin.envelope"),
            "Pinned with an Envelope: its corners follow the surface",
            [artworks](core::EditorServices& e, const core::TrackRef& surface) { return e.tracking.pin_to_surface_envelope(artworks, surface); }},
            changed, failed);
      });
    }
  }
  if (!paths.empty()) {
    auto* follow = add(menu, QStringLiteral("Follow Surface"), QStringLiteral("tracking.context.follow-surface"));
    QObject::connect(follow, &QAction::triggered, follow, [&editor, guarded, paths, changed, failed] {
      if (!guarded) return;
      start_surface_pick(editor, guarded, {"Follow Surface", QStringLiteral("tracking.follow.surface"),
          "The shape follows the surface in perspective",
          [paths](core::EditorServices& e, const core::TrackRef& surface) { return e.tracking.follow_surface(paths, surface); }},
          changed, failed);
    });
  }
  if (pinned.empty()) return;
  auto* snap = add(menu, QStringLiteral("Snap to Surface"), QStringLiteral("tracking.context.snap-surface"));
  QObject::connect(snap, &QAction::triggered, snap, [&editor, pinned, changed, failed] {
    const auto result = editor.tracking.snap_to_surface(pinned);
    if (!result.ok) failed(QString::fromStdString(result.message)); else changed();
  });
}
}  // namespace vecto::ui::windows
