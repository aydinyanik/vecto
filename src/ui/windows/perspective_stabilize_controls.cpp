#include "perspective_stabilize_controls.hpp"

#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "animation_key_button.hpp"
#include "attribute_tooltips.hpp"
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/object_constraint_settings.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
using Port = core::SurfaceStabilizePort;
constexpr std::array<Port, 3> kChecks{Port::hold, Port::smooth, Port::auto_scale};
constexpr std::array<Port, 2> kNumbers{Port::smoothing, Port::reference};
}  // namespace

PerspectiveStabilizeControls::PerspectiveStabilizeControls(core::EditorServices& editor, Targets pins, std::function<void()> changed,
                                                           std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), pins_(std::move(pins)), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("corner_pin.perspective_stabilize"));
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(5);
  // Checkboxes: Hold (on by default), Smooth (off: Lock), Auto Scale.
  static constexpr std::array<const char*, 3> check_labels{"Hold", "Smooth", "Auto Scale"};
  static constexpr std::array<const char*, 3> check_names{"corner_pin.stabilize_hold", "corner_pin.stabilize_smooth",
                                                          "corner_pin.stabilize_auto_scale"};
  auto* checks = new QHBoxLayout;
  checks->setContentsMargins(0, 0, 0, 0);
  checks->setSpacing(8);
  for (std::size_t i = 0; i < kChecks.size(); ++i) {
    auto* box = checks_[i] = new MixedStateCheckBox(QString::fromLatin1(check_labels[i]), this, kChecks[i] == Port::hold);
    box->setObjectName(QString::fromLatin1(check_names[i]));
    box->setAccessibleName(QStringLiteral("Perspective Stabilize ") + QString::fromLatin1(check_labels[i]));
    box->setToolTip(attribute_tooltip(QStringLiteral("effect.item.") + box->objectName()));
    const auto port = kChecks[i];
    keys_.push_back(component_key(editor_, box->accessibleName(), [this, port] { return addresses(port); }, [this] { refresh(); changed_(); },
                                  failed_, this, box));
    bind_property_default(box, kChecks[i] == Port::hold, [this, port](bool value) { check(port, value); });
    connect(box, &QCheckBox::clicked, this, [this, port](bool value) { check(port, value); });
    checks->addWidget(keys_.back());
    checks->addWidget(box);
  }
  checks->addStretch(1);
  root->addLayout(checks);
  // Smoothing (source frames) and the Reference Frame (a source frame number), shared scrub fields.
  static constexpr std::array<const char*, 2> number_labels{"Smoothing", "Reference Frame"};
  static constexpr std::array<const char*, 2> number_names{"corner_pin.stabilize_smoothing", "corner_pin.stabilize_reference"};
  auto* grid = new QGridLayout;
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setSpacing(5);
  for (std::size_t i = 0; i < kNumbers.size(); ++i) {
    const auto port = kNumbers[i];
    auto* numeric = numbers_[i] = ui::make_numeric_field(QString::fromLatin1(number_labels[i]), port == Port::smoothing ? 15 : 0,
        {.object_name = QString::fromLatin1(number_names[i]),
         .accessible_name = QStringLiteral("Perspective Stabilize ") + QString::fromLatin1(number_labels[i]),
         .minimum = 0, .maximum = port == Port::smoothing ? double(core::kStabilizeSmoothingMax) : 100000, .decimals = 0, .step = 1,
         .keyboard_tracking = false}, this);
    auto* field = numeric->editor();
    if (port == Port::smoothing) field->setSuffix(QStringLiteral(" f"));
    numeric->setToolTip(attribute_tooltip(QStringLiteral("effect.item.") + QString::fromLatin1(number_names[i])));
    keys_.push_back(component_key(editor_, field->accessibleName(), [this, port] { return addresses(port); }, [this] { refresh(); changed_(); },
                                  failed_, this, field));
    numeric->setLeadingWidget(keys_.back());
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, field, port](double value) {
      if (refreshing_) return;
      if (gesture_.stale() || (gesture_ && active_ != field)) finish(false);
      if (!gesture_.begin("Edit Perspective Stabilize")) return;
      active_ = field;
      if (gesture_.check(edit_number(port, value))) changed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this, field] { if (gesture_ && active_ == field) finish(false); });
    field->setEditingCanceledCallback([this, field] { if (gesture_ && active_ == field) finish(true); });
    grid->addWidget(numeric, int(i), 0);
  }
  set_here_ = new QToolButton(this);
  set_here_->setObjectName(QStringLiteral("corner_pin.stabilize_set_reference"));
  set_here_->setText(QStringLiteral("Set Reference Here"));
  set_here_->setToolTip(attribute_tooltip(QStringLiteral("effect.item.corner_pin.stabilize_set_reference")));
  grid->addWidget(set_here_, 1, 1);
  root->addLayout(grid);
  connect(set_here_, &QToolButton::clicked, this, [this] {
    // Every selected stabilize (one transaction), each snapped to its own surface's tracked frames.
    std::vector<core::Uuid> footages;
    for (const auto& entry : driven())
      if (std::ranges::find(footages, entry.owner) == footages.end()) footages.push_back(entry.owner);
    if (!footages.empty())
      if (const auto result = editor_.tracking.set_perspective_reference(footages); !result.ok) failed_(QString::fromStdString(result.message));
    refresh();
    changed_();
  });
}

core::ActionResult PerspectiveStabilizeControls::edit_number(core::SurfaceStabilizePort port, double value) {
  if (port != Port::reference) return editor_.node_graphs.edit_graph_values(addresses(port), std::round(value));
  // A typed, scrubbed or reset Reference Frame lands on the nearest frame each stabilize's surface
  // is tracked on (as the 2-D Stabilize's does), so the plate never silently stops stabilizing.
  core::ActionResult result{false, "The stabilized surface has no tracked frame to use as the Reference Frame: track it first"};
  for (const auto& entry : driven()) {
    const auto snapped = editor_.tracking.perspective_reference_snapped(entry.stabilize.surface, value);
    if (!snapped) continue;
    result = editor_.node_graphs.edit_graph_values(
        {core::surface_stabilize_address(entry.owner, entry.ref.tag, entry.stabilize.node, port)}, *snapped);
    if (!result.ok) break;
  }
  return result;
}

std::vector<PerspectiveStabilizeControls::Driven> PerspectiveStabilizeControls::driven() const {
  std::vector<Driven> found;
  const auto& document = editor_.session.document();
  for (const auto& pin : pins_())
    for (const auto& owner : document.appearance.style_owners(pin.definition))
      for (const auto& [ref, stabilize] : core::surface_stabilizes(document, owner))
        if (stabilize.effect == pin.effect &&
            std::ranges::none_of(found, [&](const Driven& d) { return d.ref == ref; }))
          found.push_back({owner, ref, stabilize});
  return found;
}

std::vector<core::AnimationPropertyAddress> PerspectiveStabilizeControls::addresses(core::SurfaceStabilizePort port) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& entry : driven()) result.push_back(core::surface_stabilize_address(entry.owner, entry.ref.tag, entry.stabilize.node, port));
  return result;
}

void PerspectiveStabilizeControls::check(core::SurfaceStabilizePort port, bool value) {
  if (refreshing_) return;
  if (gesture_) finish(false);
  auto result = editor_.session.begin_transaction("Edit Perspective Stabilize");
  if (result.ok) result = editor_.node_graphs.edit_graph_values(addresses(port), value);
  if (!result.ok) {
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    failed_(QString::fromStdString(result.message));
  } else if (const auto committed = editor_.session.commit_transaction(); !committed.ok) failed_(QString::fromStdString(committed.message));
  refresh();
  changed_();
}

void PerspectiveStabilizeControls::finish(bool cancel) { if (cancel) gesture_.cancel(); else gesture_.commit(); }

bool PerspectiveStabilizeControls::refresh() {
  refreshing_ = true;
  const auto entries = driven();
  setVisible(!entries.empty());
  const auto& displayed = editor_.session.displayed_document();
  // The sampled (keyed) values of every driven node at the current frame.
  const auto node_of = [&](const Driven& entry) -> const core::PropertyGraphNode* {
    const auto* tag = core::node_graph(displayed, entry.ref);
    return tag ? core::graph_node(*tag, entry.stabilize.node) : nullptr;
  };
  for (std::size_t i = 0; i < kChecks.size(); ++i) {
    std::optional<bool> shown;
    bool mixed{};
    for (const auto& entry : entries)
      if (const auto* node = node_of(entry)) {
        const bool value = node->boolean_values[std::size_t(kChecks[i])];
        mixed = mixed || (shown && *shown != value);
        shown = value;
      }
    const QSignalBlocker blocker(checks_[i]);
    checks_[i]->setCheckState(mixed ? Qt::PartiallyChecked : shown.value_or(kChecks[i] == Port::hold) ? Qt::Checked : Qt::Unchecked);
  }
  for (std::size_t i = 0; i < kNumbers.size(); ++i) {
    std::optional<double> shown;
    bool mixed{};
    for (const auto& entry : entries)
      if (const auto* node = node_of(entry)) {
        const double value = node->input_values[std::size_t(kNumbers[i])];
        mixed = mixed || (shown && *shown != value);
        shown = value;
      }
    set_numeric_mixed(*numbers_[i]->editor(), mixed, shown.value_or(0));
  }
  for (auto* key : keys_) key->refresh();
  refreshing_ = false;
  return !entries.empty();
}
}  // namespace vecto::ui::windows
