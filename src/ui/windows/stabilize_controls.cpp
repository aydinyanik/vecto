#include "stabilize_controls.hpp"

#include "../numeric_field_factory.hpp"
#include "attribute_tooltips.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
#include "ui_icons.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_stabilization.hpp"

#include <QtWidgets/QHBoxLayout>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
// The Motion Tracker whose tracks a Stabilize tag follows (its first track target).
core::Uuid tracker_of(const core::ConstraintTag& tag) {
  const auto found = std::ranges::find_if(tag.targets, [](const auto& target) { return target.track && !target.object.empty(); });
  return found == tag.targets.end() ? core::Uuid{} : found->object;
}
constexpr std::array kModeMembers{core::kStabilizePositionMode, core::kStabilizeRotationMode};
}  // namespace

StabilizeControls::StabilizeControls(core::EditorServices& editor, const ConstraintKindControls::Hooks& hooks,
                                     QWidget* parent, QVBoxLayout* layout)
    : editor_(editor), hooks_(hooks) {
  // Reference Frame: a source frame number; the tag stores its timestamp.
  reference_row_ = new QWidget(parent);
  auto* row = new QHBoxLayout(reference_row_);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(4);
  reference_ = ui::make_numeric_field(QStringLiteral("Reference Frame"), 0,
                                      {.object_name = QStringLiteral("constraint_tag.track.reference_frame"),
                                       .minimum = -1e7, .maximum = 1e8, .decimals = 0, .step = 1,
                                       .keyboard_tracking = false},
                                      reference_row_);
  auto* field = reference_->editor();
  reference_key_ = component_key(editor_, QStringLiteral("Reference Frame"),
                                 [this] { return hooks_.addresses(core::kStabilizeReferenceFrame); }, hooks_.changed,
                                 hooks_.failed, reference_, field);
  reference_->setLeadingWidget(reference_key_);
  row->addWidget(reference_, 1);
  set_here_ = new QToolButton(reference_row_);
  set_here_->setObjectName(QStringLiteral("constraint_tag.track.set_reference"));
  set_here_->setAccessibleName(QStringLiteral("Set Reference Here"));
  set_icon_button(set_here_, u"bookmark", attribute_tooltip(set_here_->objectName()), {16, 16});
  row->addWidget(set_here_);
  layout->addWidget(reference_row_);
  QObject::connect(field, &QDoubleSpinBox::valueChanged, parent, [this](double value) {
    if (refreshing_ || !hooks_.begin()) return;
    edit_reference(value, true);
  });
  QObject::connect(field, &QDoubleSpinBox::editingFinished, parent, [this] { hooks_.commit(); });
  field->setEditingCanceledCallback([this] { hooks_.cancel(); });
  QObject::connect(set_here_, &QToolButton::clicked, parent, [this] {
    const auto result = editor_.tracking.set_stabilize_reference(editor_.constraints.selected_tags());
    if (!result.ok && !result.message.empty()) hooks_.failed(QString::fromStdString(result.message));
    hooks_.changed();
  });
  // Lock or Smooth per channel group; the item text names the group.
  static constexpr std::array<std::array<const char*, 2>, 2> kModeLabels{
      {{"Lock Position", "Smooth Position"}, {"Lock Rotation and Scale", "Smooth Rotation and Scale"}}};
  static constexpr std::array kModeNames{"Position mode", "Rotation and Scale mode"};
  for (std::size_t i = 0; i < modes_.size(); ++i) {
    auto*& box = modes_[i];
    box = new QComboBox(parent);
    box->setObjectName(QStringLiteral("constraint_tag.") + QString::fromUtf8(kModeMembers[i].data()));
    box->setAccessibleName(QString::fromLatin1(kModeNames[i]));
    box->setPlaceholderText(QString(QChar(0x2014)));
    for (const auto* label : kModeLabels[i]) box->addItem(QString::fromLatin1(label));
    bind_combo_default(box, 0);
    mode_keys_[i] = component_key(editor_, QString::fromLatin1(kModeNames[i]), [this, i] { return hooks_.addresses(kModeMembers[i]); },
                                  hooks_.changed, hooks_.failed, parent, box);
    mode_rows_[i] = new ComponentKeyRow(box, mode_keys_[i], parent);
    layout->addWidget(mode_rows_[i]);
    QObject::connect(box, &QComboBox::activated, parent, [this, i](int index) {
      if (refreshing_ || index < 0 || std::size_t(index) >= core::kStabilizeModeChoices.size()) return;
      hooks_.edit(kModeMembers[i], std::string(core::kStabilizeModeChoices[std::size_t(index)].name), false);
    });
  }
  pair_property_rows(layout, mode_rows_[0], mode_rows_[1]);
  // Smoothing: the Smooth window's radius in source frames.
  const core::ConstraintTagSettings defaults;
  smoothing_ = ui::make_numeric_field(QStringLiteral("Smoothing"), double(defaults.smoothing),
                                      {.object_name = QStringLiteral("constraint_tag.track.smoothing"),
                                       .minimum = 0, .maximum = double(core::kStabilizeSmoothingMax), .decimals = 0,
                                       .step = 1, .keyboard_tracking = false, .suffix = QStringLiteral(" f")},
                                      parent);
  auto* smoothing = smoothing_->editor();
  smoothing_key_ = component_key(editor_, QStringLiteral("Smoothing"),
                                 [this] { return hooks_.addresses(core::kStabilizeSmoothing); }, hooks_.changed,
                                 hooks_.failed, smoothing_, smoothing);
  smoothing_->setLeadingWidget(smoothing_key_);
  layout->addWidget(smoothing_);
  QObject::connect(smoothing, &QDoubleSpinBox::valueChanged, parent, [this](double value) {
    if (refreshing_ || !hooks_.begin()) return;
    hooks_.edit(core::kStabilizeSmoothing, std::round(value), true);
  });
  QObject::connect(smoothing, &QDoubleSpinBox::editingFinished, parent, [this] { hooks_.commit(); });
  smoothing->setEditingCanceledCallback([this] { hooks_.cancel(); });
}

void StabilizeControls::edit_reference(double number, bool streaming) {
  const auto& document = editor_.session.displayed_document();
  core::TrackConstraintLookup lookup(document, editor_.timeline.current_frame(), &editor_.session.document());
  std::vector<core::PropertyEdit> edits;
  for (const auto& address : hooks_.addresses(core::kStabilizeReferenceFrame)) {
    const auto id = core::constraint_tag_of_address(address.property);
    const auto* stack = id ? document.object_constraints.find(address.owner) : nullptr;
    const auto tag = stack ? std::ranges::find(stack->tags, *id, &core::ConstraintTag::id) : decltype(stack->tags.end()){};
    if (!stack || tag == stack->tags.end()) continue;
    // Each tag's own footage numbering (the same frame number is a different timestamp per
    // source), snapped to the nearest frame the tag's tracks are tracked on (typed, scrubbed and
    // Reset values alike).
    const auto pts = core::stabilize_frame_pts(document, tracker_of(*tag), std::llround(number));
    if (const auto snapped = pts ? core::stabilize_nearest_tracked(lookup, *tag, *pts) : std::nullopt)
      edits.push_back({address.property, double(*snapped)});
  }
  if (edits.empty()) {
    hooks_.failed(QStringLiteral("The Stabilize tracks have no tracked frame to use as the Reference Frame: track them first"));
    if (!streaming) hooks_.changed();
    return;
  }
  const auto result = editor_.constraints.edit_properties(edits);
  if (!result.ok && !result.message.empty()) hooks_.failed(QString::fromStdString(result.message));
  if (!streaming) hooks_.changed();
}

void StabilizeControls::refresh(const std::vector<const core::ConstraintTag*>& tags) {
  refreshing_ = true;
  const bool shown = !tags.empty() && std::ranges::all_of(tags, [](const auto* tag) {
    return tag->kind == core::ObjectConstraintKind::stabilize;
  });
  reference_row_->setVisible(shown);
  for (auto* row : mode_rows_) row->setVisible(shown);
  smoothing_->setVisible(shown);
  if (shown) {
    const auto& document = editor_.session.displayed_document();
    const auto number = [&](const core::ConstraintTag* tag) {
      return core::stabilize_frame_number(document, tracker_of(*tag), tag->settings.reference_frame);
    };
    const auto first = number(tags.front());
    const bool mixed = std::ranges::any_of(tags, [&](const auto* tag) { return number(tag) != first; });
    set_numeric_mixed(*reference_->editor(), mixed, double(first.value_or(0)));
    reference_->setEnabled(first.has_value() || mixed);
    reference_key_->refresh();
    const auto& settings = tags.front()->settings;
    const std::array modes{settings.position_mode, settings.rotation_mode};
    for (std::size_t i = 0; i < modes_.size(); ++i) {
      const bool differs = std::ranges::any_of(tags, [&](const auto* tag) {
        return (i ? tag->settings.rotation_mode : tag->settings.position_mode) != modes[i];
      });
      modes_[i]->setCurrentIndex(differs ? -1 : int(modes[i]));
      mode_keys_[i]->refresh();
    }
    set_numeric_mixed(*smoothing_->editor(),
                      std::ranges::any_of(tags, [&](const auto* tag) { return tag->settings.smoothing != settings.smoothing; }),
                      double(settings.smoothing));
    // Smoothing applies to a group set to Smooth.
    const bool smooth = std::ranges::any_of(tags, [](const auto* tag) {
      return tag->settings.position_mode == core::StabilizeMode::smooth || tag->settings.rotation_mode == core::StabilizeMode::smooth;
    });
    smoothing_->setEnabled(smooth);
    smoothing_->setToolTip(attribute_tooltip(smooth ? QStringLiteral("constraint_tag.track.smoothing")
                                                    : QStringLiteral("tracking.stabilize.smoothing-locked")));
    smoothing_key_->refresh();
  }
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
