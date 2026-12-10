#include "tracking_field_link.hpp"

#include "attribute_tooltips.hpp"
#include "node_graph_node.hpp"
#include "track_constraint_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/node_presets.hpp"
#include "vecto/core/property_link.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/track_link.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "../field_menu_command.hpp"

#include <QtGui/QAction>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>

#include <algorithm>
#include <cstdint>
#include <utility>

namespace vecto::ui::windows {
namespace {
std::vector<core::NodeGraphRef>& pending_sampling() {
  static std::vector<core::NodeGraphRef> pending;
  return pending;
}
// The links Link to Track just created (no track yet) and the history step that created them.
struct FreshLinks final {
  std::vector<core::NodeGraphRef> refs;
  std::uint64_t history{};
};
FreshLinks& fresh_links() {
  static FreshLinks fresh;
  return fresh;
}
// Whether a link already drives the property (a Link Property or a track link).
bool linked(const core::Document& document, const core::AnimationPropertyAddress& address) {
  return std::ranges::any_of(core::graphs_writing_property(document, address.owner, address.property), [&](const core::NodeGraphRef& ref) {
    const auto* tag = core::node_graph(document, ref);
    return tag && core::property_link(document, ref.owner, *tag);
  });
}
QAction* link_action(QMenu& menu, const QString& text, const char* name, bool enabled) {
  auto* action = menu.addAction(text);
  action->setObjectName(QString::fromUtf8(name));
  action->setToolTip(attribute_tooltip(QString::fromUtf8(name)));
  action->setEnabled(enabled);
  return action;
}
}  // namespace

void request_track_link_sampling(const std::vector<core::NodeGraphRef>& links) { pending_sampling() = links; }

bool take_track_link_sampling(const std::vector<core::NodeGraphRef>& links) {
  auto& pending = pending_sampling();
  const bool found = std::ranges::any_of(links, [&](const auto& ref) { return std::ranges::find(pending, ref) != pending.end(); });
  if (found) pending.clear();
  return found;
}

bool abandon_unpicked_track_links(core::EditorServices& editor) {
  // A tracker row without selected tracks re-arms the sampler: still picking.
  if (fresh_links().refs.empty() || editor.tracking.sampling()) return false;
  const auto fresh = std::exchange(fresh_links(), {});
  const auto& document = editor.session.document();
  const bool unpicked = std::ranges::all_of(fresh.refs, [&](const core::NodeGraphRef& ref) {
    const auto* tag = core::node_graph(document, ref);
    const auto link = tag ? core::property_link(document, ref.owner, *tag) : std::nullopt;
    return link && link->track && link->track->tracker.empty();
  });
  if (!unpicked || editor.session.history_revision() != fresh.history || editor.session.undo_label() != "Link to Track") return false;
  if (!editor.session.undo().ok) return false;
  editor.tracking.status("Link to Track cancelled: no track was picked");
  return true;
}

void add_track_link_actions(QMenu& menu, core::EditorServices& editor, const std::vector<core::AnimationPropertyAddress>& targets,
                            QWidget* field, QObject* receiver, bool enabled, std::function<void()> changed,
                            std::function<void(QString)> failed, std::function<void()> show_controls) {
  const auto& document = editor.session.document();
  if (document.motion_tracking.all().empty()) return;  // nothing to link to
  std::vector<core::AnimationPropertyAddress> scalar, whole;
  bool component{};
  for (const auto& address : targets) {
    if (!core::track_link_target(document, address.owner, address.property) || linked(document, address)) continue;
    scalar.push_back(address);
    if (const auto vector = core::property_link_whole_vector(document, address.owner, address.property)) {
      component = true;
      const core::AnimationPropertyAddress pair{address.owner, vector->id};
      if (core::track_link_target(document, pair.owner, pair.property) && !linked(document, pair) &&
          std::ranges::find(whole, pair) == whole.end())
        whole.push_back(pair);
    }
  }
  if (scalar.empty()) return;
  const auto run = [&editor, field, receiver, changed, failed, show_controls](std::vector<core::AnimationPropertyAddress> chosen) {
    ui::run_field_menu_command(field, receiver, [&editor, chosen, changed, failed, show_controls] {
      std::vector<core::NodeGraphRef> created;
      const auto result = editor.tracking.link_to_track(chosen, &created);
      if (!result.ok) failed(QString::fromStdString(result.message));
      if (result.ok) {
        request_track_link_sampling(created);
        fresh_links() = {created, editor.session.history_revision()};
        editor.tracking.status("Pick a track: click a tracking marker");
      }
      changed();
      if (result.ok) show_controls();
    });
  };
  // A Vec2D component field links the whole pair (the common case) or only this component.
  if (component && !whole.empty()) {
    QObject::connect(link_action(menu, QStringLiteral("Link to Track"), "tracking.link.menu", enabled), &QAction::triggered, receiver,
                     [run, whole] { run(whole); });
    const bool second = scalar.front().property.ends_with(".y") || scalar.front().property.ends_with("_y");
    QObject::connect(link_action(menu, second ? QStringLiteral("Link Y to Track") : QStringLiteral("Link X to Track"),
                                 "tracking.link.component", enabled),
                     &QAction::triggered, receiver, [run, scalar] { run(scalar); });
    return;
  }
  QObject::connect(link_action(menu, QStringLiteral("Link to Track"), "tracking.link.menu", enabled), &QAction::triggered, receiver,
                   [run, scalar] { run(scalar); });
}

QString assign_graph_track(core::EditorServices& editor, const core::NodeGraphRef& ref, const core::Uuid& node,
                           const std::optional<core::TrackRef>& track) {
  const auto& document = editor.session.document();
  const auto authored = core::graph_authored_ref(document, ref);
  const auto* graph = core::node_graph(document, authored);
  if (!graph) return QStringLiteral("The graph no longer exists");
  auto next = *graph;
  auto* sample = core::graph_node(next, node);
  if (!sample || !core::graph_samples_track(sample->kind)) return QStringLiteral("The Track Sample no longer exists");
  core::set_graph_track(*sample, track);
  if (track)
    if (const auto* tracker = document.motion_tracking.find(track->tracker))
      if (const auto* point = tracker->points.find(track->track)) sample->name = point->name;
  const auto result = editor.node_graphs.replace_node_graph(authored, std::move(next));
  return result.ok ? QString{} : QString::fromStdString(result.message);
}

namespace {
QString pick_graph_track(core::EditorServices& editor, const core::NodeGraphRef& ref, const core::Uuid& node,
                         const std::optional<TrackPick>& pick) {
  const auto track = pick ? std::optional{core::TrackRef{pick->tracker, pick->tracks.front()}} : std::nullopt;
  const auto& document = editor.session.document();
  if (const auto* tag = ref.path.empty() ? core::node_graph(document, ref) : nullptr)
    if (const auto link = core::property_link(document, ref.owner, *tag); link && link->track && link->read == node) {
      const auto result = editor.tracking.set_link_track({ref}, track.value_or(core::TrackRef{}));
      if (result.ok && !result.message.empty()) editor.tracking.status(result.message);
      return result.ok ? QString{} : QString::fromStdString(result.message);
    }
  return assign_graph_track(editor, ref, node, track);
}
}  // namespace

QWidget* make_track_sample_row(core::EditorServices& editor, const core::NodeGraphRef& ref, const core::Uuid& node,
                               std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent) {
  auto* row = new QWidget(parent);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
  auto* label = new QLabel(QStringLiteral("Track"), row);
  label->setMinimumWidth(56);
  layout->addWidget(label);
  auto* picker = make_track_picker(editor, row, [&editor, ref, node, changed, failed](std::optional<TrackPick> pick) {
    const auto message = pick_graph_track(editor, ref, node, pick);
    if (!message.isEmpty()) failed(message);
    changed();
  });
  picker->setObjectName(QStringLiteral("tracking.sample.track"));
  picker->setToolTip(attribute_tooltip(picker->objectName()));
  if (const auto* graph = core::node_graph(editor.session.document(), ref))
    if (const auto* sample = core::graph_node(*graph, node))
      if (const auto track = core::graph_track_of(*sample); track && !track->tracker.empty()) picker->setReference(*track);
  layout->addWidget(picker, 1);
  return row;
}

void bind_track_sample_card(core::EditorServices& editor, NodeGraphNode& card, const core::NodeGraphRef& ref, QWidget* scope,
                            std::function<void()> changed, std::function<void(QString)> failed) {
  auto* picker = static_cast<TrackReferencePicker*>(make_graph_track_picker(editor, ref, card.node().id, scope, std::move(changed), std::move(failed), &card));
  card.setTrackControls(picker, [picker](const core::PropertyGraphNode& current) {
    const auto track = core::graph_track_of(current);
    picker->setReference(track && !track->tracker.empty() ? track : std::nullopt);
  });
}
QWidget* make_graph_track_picker(core::EditorServices& editor, const core::NodeGraphRef& ref, const core::Uuid& node, QWidget* scope,
    std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent) {
  auto* picker = make_track_picker(editor, parent, [&editor, ref, node, changed, failed](std::optional<TrackPick> pick) {
    const auto message = pick_graph_track(editor, ref, node, pick);
    if (!message.isEmpty()) failed(message);
    changed();
  }, scope);
  picker->setObjectName(QStringLiteral("tracking.sample.track"));
  picker->setToolTip(attribute_tooltip(picker->objectName()));
  return picker;
}
}  // namespace vecto::ui::windows
