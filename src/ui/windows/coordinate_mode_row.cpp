#include "coordinate_mode_row.hpp"

#include "../numeric_field.hpp"
#include "animation_key_button.hpp"
#include "attribute_tooltips.hpp"
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "vecto/core/deformer_commands.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/surface_pin.hpp"
#include "vecto/core/tracking_commands.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>

#include <algorithm>
#include <variant>

namespace vecto::ui::windows {
QString coordinate_destinations_label(bool artboard) {
  return artboard ? QStringLiteral("Destinations · Artboard") : QStringLiteral("Destinations · Owner Local");
}

std::array<core::Point, 4> shown_envelope_corners(const core::EditorServices& editor, const core::BendIntent& envelope) {
  // The displayed frame's Envelope (sampled values: the published frame keeps authored values, never
  // a graph's), with this frame's graph writes of its corners, mode and cage folded in, so a
  // graph-driven cage places the handles too.
  const auto* sampled = editor.session.displayed_document().find_bend(envelope.id);
  auto shown = sampled ? *sampled : envelope;
  for (const auto& write : editor.node_graphs.graph_evaluation().writes) {
    if (write.owner != envelope.id) continue;
    if (write.property == core::kEnvelopeCoordinateMode) {
      if (const auto* text = std::get_if<std::string>(&write.value))
        if (const auto mode = core::parse_envelope_coordinate_mode(*text)) shown.envelope_coordinate_mode = *mode;
      continue;
    }
    const auto* number = std::get_if<double>(&write.value);
    if (!number) continue;
    if (write.property == core::kBendWidth) { shown.width = *number; continue; }
    if (write.property == core::kBendHeight) { shown.height = *number; continue; }
    const auto at = std::ranges::find(core::kEnvelopeCornerProperties, write.property);
    if (at == core::kEnvelopeCornerProperties.end()) continue;
    const auto index = std::size_t(at - core::kEnvelopeCornerProperties.begin());
    (index % 2 ? shown.envelope_corners[index / 2].y : shown.envelope_corners[index / 2].x) = *number;
  }
  return core::envelope_local_corners(shown);
}

QComboBox* coordinate_mode_combo(QWidget* parent, std::string_view property, CoordinateModeOwner owner) {
  auto* field = new QComboBox(parent);
  field->setObjectName(QString::fromUtf8(property.data(), qsizetype(property.size())));
  if (owner == CoordinateModeOwner::corner_pin) {
    field->setAccessibleName(QStringLiteral("Corner Pin Coordinate Mode"));
    field->addItem(QStringLiteral("Offsets"), QStringLiteral("offsets"));
  } else {
    field->setAccessibleName(QStringLiteral("Envelope Coordinate Mode"));
    // The Envelope's original values are cage fractions, not offsets.
    field->addItem(QStringLiteral("Normalized · Cage"), QStringLiteral("normalized"));
  }
  field->addItem(coordinate_destinations_label(false), QStringLiteral("destinations"));
  // The Corner Pin's FX binding supplies its own tooltip ("effect.item.corner_pin.coordinate_mode").
  if (owner == CoordinateModeOwner::envelope) field->setToolTip(attribute_tooltip(field->objectName()));
  return field;
}

EnvelopeCoordinateRow::EnvelopeCoordinateRow(core::EditorServices& editor, std::function<void()> changed,
                                             std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("envelopeCoordinateRow"));
  combo_ = coordinate_mode_combo(this, core::kEnvelopeCoordinateMode, CoordinateModeOwner::envelope);
  key_ = authored_property_key(editor_, std::string(core::kEnvelopeCoordinateMode), changed_, failed_, combo_, this);
  // Reset (the field menu) is a mode switch too: it converts like a choice.
  bind_property_default(combo_, 0, [this](int index) { switch_mode(index); });
  interpolation_ = new QComboBox(this);
  interpolation_->setObjectName(QString::fromUtf8(core::kEnvelopeInterpolation.data(), qsizetype(core::kEnvelopeInterpolation.size())));
  interpolation_->setAccessibleName(QStringLiteral("Envelope Interpolation"));
  interpolation_->addItem(QStringLiteral("Bilinear"), QStringLiteral("bilinear"));
  interpolation_->addItem(QStringLiteral("Perspective"), QStringLiteral("perspective"));
  interpolation_->setToolTip(attribute_tooltip(interpolation_->objectName()));
  interpolation_key_ = authored_property_key(editor_, std::string(core::kEnvelopeInterpolation), changed_, failed_, interpolation_, this);
  bind_property_default(interpolation_, 0, [this](int index) { set_interpolation(index); });
  auto* layout = new QGridLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setHorizontalSpacing(5);
  layout->setVerticalSpacing(4);
  layout->setColumnStretch(2, 1);
  const auto row = [&](int at, AnimationKeyButton* key, const QString& text, QComboBox* field) {
    auto* label = new QLabel(text, this);
    label->setBuddy(field);
    layout->addWidget(key, at, 0);
    layout->addWidget(label, at, 1);
    layout->addWidget(field, at, 2);
  };
  row(0, key_, QStringLiteral("Coordinates"), combo_);
  row(1, interpolation_key_, QStringLiteral("Interpolation"), interpolation_);
  connect(combo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) { switch_mode(index); });
  connect(interpolation_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) { set_interpolation(index); });
  // A surface-pinned Envelope: its corners can take the surface's own, and one Hold keeps the last
  // valid corners on lost frames (the pin's Surface Sample; on by default).
  surface_ = new QWidget(this);
  auto* surface = new QHBoxLayout(surface_);
  surface->setContentsMargins(0, 0, 0, 0);
  surface->setSpacing(5);
  snap_ = new QToolButton(surface_);
  snap_->setObjectName(QStringLiteral("envelope.snap_surface"));
  snap_->setText(QStringLiteral("Snap to Surface"));
  snap_->setToolTip(attribute_tooltip(snap_->objectName()));
  hold_ = new MixedStateCheckBox(QStringLiteral("Hold"), surface_, true);
  hold_->setObjectName(QStringLiteral("envelope.surface_hold"));
  hold_->setAccessibleName(QStringLiteral("Envelope Surface Pin Hold"));
  hold_->setToolTip(attribute_tooltip(hold_->objectName()));
  hold_key_ = component_key(editor_, hold_->accessibleName(), [this] { return hold_addresses(); }, [this] { refresh_surface(); changed_(); },
                            failed_, surface_, hold_);
  surface->addWidget(hold_key_);
  surface->addWidget(hold_);
  surface->addStretch(1);
  surface->addWidget(snap_);
  layout->addWidget(surface_, 2, 0, 1, 3);
  connect(snap_, &QToolButton::clicked, this, [this] {
    const auto result = editor_.tracking.snap_to_surface(pinned());
    if (!result.ok) failed_(QString::fromStdString(result.message));
    changed_();
  });
  connect(hold_, &QCheckBox::clicked, this, [this](bool value) {
    if (refreshing_) return;
    auto result = editor_.session.begin_transaction("Edit Surface Pin Hold");
    if (result.ok) result = editor_.node_graphs.edit_graph_values(hold_addresses(), value);
    if (result.ok) result = editor_.session.commit_transaction();
    else if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    if (!result.ok) failed_(QString::fromStdString(result.message));
    changed_();
  });
}

std::vector<core::Uuid> EnvelopeCoordinateRow::pinned() const {
  std::vector<core::Uuid> owners;
  const auto& document = editor_.session.document();
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (const auto* bend = document.find_bend(id); bend && bend->kind == core::DeformerKind::envelope &&
        std::ranges::any_of(core::surface_pins(document, id), [](const auto& entry) { return entry.second.envelope; }))
      owners.push_back(id);
  return owners;
}

std::vector<core::AnimationPropertyAddress> EnvelopeCoordinateRow::hold_addresses() const {
  std::vector<core::AnimationPropertyAddress> addresses;
  const auto& document = editor_.session.document();
  for (const auto& owner : pinned())
    for (const auto& [ref, pin] : core::surface_pins(document, owner))
      if (pin.envelope) addresses.push_back(core::surface_pin_hold_address(owner, ref.tag, pin));
  return addresses;
}

void EnvelopeCoordinateRow::refresh_surface() {
  const auto owners = pinned();
  surface_->setVisible(!owners.empty());
  if (owners.empty()) return;
  // The sampled (keyed) Hold of every pin at the current frame.
  std::optional<bool> shown;
  bool mixed{};
  const auto& displayed = editor_.session.displayed_document();
  for (const auto& owner : owners)
    for (const auto& [ref, pin] : core::surface_pins(displayed, owner)) {
      const auto* tag = pin.envelope ? core::node_graph(displayed, ref) : nullptr;
      if (const auto* sample = tag ? core::graph_node(*tag, pin.sample) : nullptr) {
        if (shown && *shown != sample->boolean_values[0]) mixed = true;
        shown = sample->boolean_values[0];
      }
    }
  const QSignalBlocker blocker(hold_);
  hold_->setCheckState(mixed ? Qt::PartiallyChecked : shown.value_or(true) ? Qt::Checked : Qt::Unchecked);
  hold_key_->refresh();
}

void EnvelopeCoordinateRow::set_interpolation(int index) {
  if (refreshing_ || index < 0) return;
  const auto result = editor_.properties.set_properties(
      {{std::string(core::kEnvelopeInterpolation), interpolation_->itemData(index).toString().toStdString()}}, "Set Envelope Interpolation");
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
}

void EnvelopeCoordinateRow::bind_corners(const std::array<vecto::ui::NumericField*, 8>& corners) {
  corners_ = corners;
  for (std::size_t i = 0; i < corners_.size(); ++i)
    if (corners_[i])
      corners_[i]->editor()->setResetCallback([this, i] {
        const auto result = editor_.deformers.reset_envelope_corner(i);
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_();
      });
}

void EnvelopeCoordinateRow::refresh(const core::PropertyDescriptor* mode, const core::PropertyDescriptor* interpolation) {
  refreshing_ = true;
  setVisible(mode != nullptr);
  set_combo_choice(*combo_, mode);
  set_combo_choice(*interpolation_, interpolation);
  key_->refresh();
  interpolation_key_->refresh();
  if (mode) refresh_surface();
  // Destinations are owner-local positions (px); Normalized values are cage fractions.
  const bool destinations = mode && !mode->mixed && mode->common_value &&
                            std::holds_alternative<std::string>(*mode->common_value) &&
                            std::get<std::string>(*mode->common_value) == "destinations";
  // The bounds of the sampled mode: owner-local positions reach the coordinate limit; cage
  // fractions stay within +-1000 cages (a mixed or Destinations selection keeps the full range).
  const bool normalized = mode && !mode->mixed && mode->common_value &&
                          std::holds_alternative<std::string>(*mode->common_value) &&
                          std::get<std::string>(*mode->common_value) == "normalized";
  const double limit = normalized ? 1'000.0 : 1'000'000.0;
  for (auto* field : corners_) {
    if (!field) continue;
    const QSignalBlocker blocker(field->editor());
    field->editor()->setDecimals(destinations ? 2 : 4);
    field->editor()->setSuffix(destinations ? QStringLiteral(" px") : QString{});
    field->editor()->setRange(-limit, limit);
  }
  refreshing_ = false;
}

void EnvelopeCoordinateRow::switch_mode(int index) {
  if (refreshing_ || index < 0) return;
  const auto parsed = core::parse_envelope_coordinate_mode(combo_->itemData(index).toString().toStdString());
  if (!parsed) return;
  std::size_t kept{};
  const auto result = editor_.deformers.set_envelope_coordinate_mode(*parsed, kept);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else if (kept)
    failed_(QStringLiteral("Corners kept their values on %1 Envelope(s): the corners or the cage are keyed or "
                           "graph-driven, or the cage is degenerate, so the content may jump").arg(kept));
  changed_();
}
}  // namespace vecto::ui::windows
