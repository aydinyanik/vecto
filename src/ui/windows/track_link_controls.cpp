#include "track_link_controls.hpp"

#include "attribute_tooltips.hpp"
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "tracking_field_link.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/track_link.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {
namespace {
QLabel* row_label(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setMinimumWidth(56);
  return label;
}
QString text(std::string_view value) { return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())); }
template <class Widget>
Widget* named(Widget* widget, const char* name) {
  widget->setObjectName(QString::fromUtf8(name));
  widget->setToolTip(attribute_tooltip(widget->objectName()));
  return widget;
}
}  // namespace

TrackLinkControls::TrackLinkControls(core::EditorServices& editor, std::function<std::vector<core::NodeGraphRef>()> links,
                                     std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor),
      // Track links only: an ordinary Link Property on the same target (mixed selection) is not edited here.
      links_([&editor, source = std::move(links)] {
        auto refs = source();
        const auto& document = editor.session.document();
        std::erase_if(refs, [&](const core::NodeGraphRef& ref) {
          const auto* tag = core::node_graph(document, ref);
          const auto link = tag ? core::property_link(document, ref.owner, *tag) : std::nullopt;
          return !link || !link->track;
        });
        return refs;
      }),
      changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("trackLinkControls"));
  auto* grid = new QGridLayout(this);
  grid->setContentsMargins(0, 0, 0, 0); grid->setHorizontalSpacing(6); grid->setVerticalSpacing(6);
  track_ = make_track_picker(editor_, this, [this](std::optional<TrackPick> pick) {
    apply(editor_.tracking.set_link_track(links_(), pick ? core::TrackRef{pick->tracker, pick->tracks.front()} : core::TrackRef{}));
  }, nullptr, [this](bool on) {
    // A pick assigns right after the sampler stops; once the events settle, an abandoned sampler
    // of a just-created link takes the empty link back out of the history.
    if (!on) QTimer::singleShot(0, this, [this] {
      if (!abandon_unpicked_track_links(editor_)) return;
      for (auto* cursor = parentWidget(); cursor; cursor = cursor->parentWidget())
        if (cursor->objectName() == QStringLiteral("nodeFxFlyout")) { cursor->hide(); break; }
      changed_();
    });
  });
  named(track_, "tracking.link.track");
  track_->setLabels(QStringLiteral("Track"), QStringLiteral("Pick a track"),
                    QStringLiteral("Click a tracking marker on the canvas, drop a Tracks list row, or pick or drop a Motion "
                                   "Tracker in the Object Manager to use its first selected track"),
                    QStringLiteral("Clear the track"));
  grid->addWidget(row_label(QStringLiteral("Track"), this), 0, 0);
  grid->addWidget(track_, 0, 1);
  output_ = named(new QComboBox(this), "tracking.link.output");
  connect(output_, &QComboBox::activated, this, [this](int index) {
    if (!refreshing_) apply(editor_.tracking.set_track_link_output(links_(), static_cast<core::TrackLinkOutput>(output_->itemData(index).toInt())));
  });
  output_label_ = row_label(QStringLiteral("Output"), this);
  grid->addWidget(output_label_, 1, 0);
  grid->addWidget(output_, 1, 1);
  space_ = named(new QComboBox(this), "tracking.link.space");
  for (const auto space : {core::TrackSampleSpace::destination_parent, core::TrackSampleSpace::destination_local,
                           core::TrackSampleSpace::artboard, core::TrackSampleSpace::footage_local, core::TrackSampleSpace::source_pixels})
    space_->addItem(text(core::track_sample_space_label(space)), static_cast<int>(space));
  connect(space_, &QComboBox::activated, this, [this](int index) {
    if (!refreshing_) apply(editor_.tracking.set_track_link_space(links_(), static_cast<core::TrackSampleSpace>(space_->itemData(index).toInt())));
  });
  grid->addWidget(row_label(QStringLiteral("Space"), this), 2, 0);
  grid->addWidget(space_, 2, 1);
  mode_ = named(new QComboBox(this), "tracking.link.mode");
  for (const auto mode : {core::PropertyLinkMode::replace, core::PropertyLinkMode::add})
    mode_->addItem(text(core::property_link_mode_name(mode)), static_cast<int>(mode));
  connect(mode_, &QComboBox::activated, this, [this](int index) {
    if (!refreshing_) apply(editor_.tracking.set_track_link_mode(links_(), static_cast<core::PropertyLinkMode>(mode_->itemData(index).toInt())));
  });
  grid->addWidget(row_label(QStringLiteral("Mode"), this), 3, 0);
  grid->addWidget(mode_, 3, 1);
  auto* switches = new QHBoxLayout;
  switches->setSpacing(6);
  hold_ = named(new MixedStateCheckBox(QStringLiteral("Hold"), this, false), "tracking.link.hold");
  hold_key_ = component_key(editor_, QStringLiteral("Track Hold"), [this] { return sample_flag_addresses(false); }, [this] { changed_(); }, failed_, this, hold_);
  hold_key_->hide();
  connect(hold_, &QCheckBox::clicked, this, [this](bool value) {
    if (!refreshing_) apply(editor_.node_graphs.edit_graph_values(sample_flag_addresses(false), value));
  });
  switches->addWidget(hold_);
  // Use Solved Point (WRAP-A #6): the Track constraint's sampling through the Track Sample's second input.
  solved_point_ = named(new MixedStateCheckBox(QStringLiteral("Solved Point"), this, false), "tracking.link.solved-point");
  solved_point_key_ = component_key(editor_, QStringLiteral("Track Solved Point"), [this] { return sample_flag_addresses(true); },
                                    [this] { changed_(); }, failed_, this, solved_point_);
  solved_point_key_->hide();
  connect(solved_point_, &QCheckBox::clicked, this, [this](bool value) {
    if (!refreshing_) apply(editor_.node_graphs.edit_graph_values(sample_flag_addresses(true), value));
  });
  switches->addWidget(solved_point_);
  active_ = named(new MixedStateCheckBox(QStringLiteral("Active"), this, true), "tracking.link.active");
  active_key_ = component_key(editor_, QStringLiteral("Link Active"), [this] { return enabled_addresses(); }, [this] { changed_(); }, failed_, this, active_);
  active_key_->hide();
  connect(active_, &QCheckBox::clicked, this, [this](bool value) {
    if (!refreshing_) apply(editor_.node_graphs.edit_graph_values(enabled_addresses(), value));
  });
  switches->addWidget(active_, 1);
  grid->addLayout(switches, 4, 0, 1, 2);
  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(6);
  reset_ = named(new QPushButton(QStringLiteral("Reset Offset"), this), "tracking.link.reset");
  connect(reset_, &QPushButton::clicked, this, [this] { apply(editor_.tracking.reset_track_link_offsets(links_())); });
  buttons->addWidget(reset_);
  auto* disconnect = named(new QPushButton(QStringLiteral("Disconnect"), this), "tracking.link.disconnect");
  connect(disconnect, &QPushButton::clicked, this, [this] { apply(editor_.node_graphs.disconnect_property_links(links_())); });
  buttons->addWidget(disconnect);
  buttons->addStretch(1);
  grid->addLayout(buttons, 5, 0, 1, 2);
  grid->setColumnStretch(1, 1);
  refresh();
}

void TrackLinkControls::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  // Link to Track arms the sampler as these controls appear: the next click on a marker links
  // the track. Only shown controls take the request (an unopened Nodes tab also builds them).
  if (take_track_link_sampling(links_()))
    QTimer::singleShot(0, track_, [this] { if (isVisible()) track_->arm(); });
}

std::vector<core::AnimationPropertyAddress> TrackLinkControls::sample_flag_addresses(bool solved_point) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto& document = editor_.session.document();
  for (const auto& ref : links_())
    if (const auto* tag = core::node_graph(document, ref))
      if (const auto link = core::property_link(document, ref.owner, *tag); link && link->track)
        result.push_back(solved_point ? core::track_link_solved_point_address(ref, *link) : core::track_link_hold_address(ref, *link));
  return result;
}

std::vector<core::AnimationPropertyAddress> TrackLinkControls::enabled_addresses() const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& ref : links_()) result.push_back({ref.owner, core::graph_enabled_property(ref.tag)});
  return result;
}

void TrackLinkControls::apply(const core::ActionResult& result) {
  if (!result.ok && !result.message.empty()) failed_(QString::fromStdString(result.message));
  else if (result.ok && !result.message.empty()) editor_.tracking.status(result.message);
  changed_();
}

void TrackLinkControls::refresh() {
  const auto& document = editor_.session.document();
  const auto links = links_();
  std::optional<core::PropertyLink> link;
  std::optional<core::GraphWriteProperty> target;
  bool mixed_track{}, mixed_output{}, mixed_space{}, mixed_mode{}, keyed_space{};
  for (const auto& ref : links) {
    const auto* tag = core::node_graph(document, ref);
    const auto parsed = tag ? core::property_link(document, ref.owner, *tag) : std::nullopt;
    if (!parsed || !parsed->track) continue;
    keyed_space |= document.find_container_animation_track(ref.owner, core::graph_parameter_property(ref.tag, parsed->read, "mode")) != nullptr;
    if (!link) { link = parsed; target = core::track_link_target(document, ref.owner, parsed->target); continue; }
    mixed_track |= parsed->track != link->track;
    mixed_output |= parsed->output != link->output;
    mixed_mode |= parsed->mode != link->mode;
  }
  // Space shows the sampled (keyed) mode at the current frame. Changing it is a structural rewire
  // that re-captures the Offset, so a keyed Space is edited through its graph keys instead.
  const auto& displayed = editor_.session.displayed_document();
  std::optional<core::TrackSampleSpace> space;
  for (const auto& ref : links) {
    const auto* tag = core::node_graph(displayed, ref);
    const auto parsed = tag ? core::property_link(displayed, ref.owner, *tag) : std::nullopt;
    if (!parsed || !parsed->track) continue;
    mixed_space |= space && *space != parsed->space;
    space = parsed->space;
  }
  refreshing_ = true;
  const bool tracked = link && link->track && !link->track->tracker.empty();
  track_->setReference(tracked ? link->track : std::nullopt);
  track_->setMixed(mixed_track);
  // A Vec2D field reads Position; a Number field picks its output.
  std::vector<core::TrackLinkOutput> outputs;
  if (target) outputs = core::track_link_outputs(*target);
  if (output_->count() != static_cast<int>(outputs.size())) {
    output_->clear();
    for (const auto output : outputs) output_->addItem(text(core::track_link_output_label(output)), static_cast<int>(output));
  }
  const bool scalar = outputs.size() > 1;
  output_->setVisible(scalar); output_label_->setVisible(scalar);
  output_->setCurrentIndex(mixed_output || !link ? -1 : output_->findData(static_cast<int>(link->output)));
  output_->setPlaceholderText(QStringLiteral("Mixed"));
  space_->setCurrentIndex(mixed_space || !space ? -1 : space_->findData(static_cast<int>(*space)));
  space_->setPlaceholderText(QStringLiteral("Mixed"));
  space_->setEnabled(!keyed_space);
  space_->setToolTip(keyed_space ? QStringLiteral("Space is animated in the node graph") : attribute_tooltip(space_->objectName()));
  // The shared field help tooltip appends this status under the row's description.
  space_->setProperty("animationStatusTip", keyed_space ? QStringLiteral("Space is animated in the node graph") : QString{});
  mode_->setCurrentIndex(mixed_mode || !link ? -1 : mode_->findData(static_cast<int>(link->mode)));
  mode_->setPlaceholderText(QStringLiteral("Mixed"));
  reset_->setEnabled(tracked);
  // Hold, Solved Point and Active show the sampled (keyed) state at the current frame.
  std::optional<bool> hold, solved, active;
  bool mixed_hold{}, mixed_solved{}, mixed_active{};
  for (const auto& ref : links) {
    const auto* tag = core::node_graph(displayed, ref);
    if (!tag) continue;
    if (active && *active != tag->enabled) mixed_active = true;
    active = tag->enabled;
    const auto parsed = core::property_link(displayed, ref.owner, *tag);
    const auto* sample = parsed && parsed->track ? core::graph_node(*tag, parsed->read) : nullptr;
    if (!sample) continue;
    if (hold && *hold != sample->boolean_values[0]) mixed_hold = true;
    hold = sample->boolean_values[0];
    if (solved && *solved != sample->boolean_values[1]) mixed_solved = true;
    solved = sample->boolean_values[1];
  }
  hold_->setCheckState(mixed_hold ? Qt::PartiallyChecked : hold.value_or(false) ? Qt::Checked : Qt::Unchecked);
  solved_point_->setCheckState(mixed_solved ? Qt::PartiallyChecked : solved.value_or(false) ? Qt::Checked : Qt::Unchecked);
  active_->setCheckState(mixed_active ? Qt::PartiallyChecked : active.value_or(true) ? Qt::Checked : Qt::Unchecked);
  hold_key_->refresh();
  solved_point_key_->refresh();
  active_key_->refresh();
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
