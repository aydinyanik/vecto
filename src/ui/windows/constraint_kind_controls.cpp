#include "constraint_kind_controls.hpp"

#include "../numeric_field_factory.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
#include "stabilize_controls.hpp"

#include "vecto/core/camera_solve.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>

namespace vecto::ui::windows {
namespace {
// A Landmark tag's Distance places along a rotation-only solve's directions; a landmark with depth
// has its own position (TRACK-003 T3b fix m4). Unknown (no solve yet): editable.
bool landmark_distance_used(const core::Document& document, const core::ConstraintTag& tag) {
  return std::ranges::any_of(tag.targets, [&](const core::ConstraintTarget& target) {
    const auto* tracker = document.motion_tracking.find(target.object);
    return !tracker || !tracker->solve || tracker->solve->outcome != core::CameraSolveOutcome::camera_and_depth;
  });
}
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
bool all_of_kinds(const std::vector<const core::ConstraintTag*>& tags, core::ConstraintKindMask kinds) {
  return std::ranges::all_of(tags, [&](const auto* tag) { return (kinds & core::constraint_kind_bit(tag->kind)) != 0; });
}
// Limit rows pair minimum and maximum per channel; Spring Chain rows pair Root and Tip.
bool paired_first(std::string_view id) {
  return (id.starts_with("limit.") && id.ends_with("_min")) || (id.starts_with("chain.") && id.ends_with("_root"));
}
}  // namespace

ConstraintKindControls::ConstraintKindControls(core::EditorServices& editor, Hooks hooks, QWidget* parent,
                                               QVBoxLayout* layout)
    : editor_(editor), hooks_(std::move(hooks)) {
  const core::ConstraintTagSettings defaults;
  const auto combo = [&](QComboBox*& box, QWidget*& row, AnimationKeyButton*& key, std::string_view member,
                         const auto& choices, QString name, QString label) {
    box = new QComboBox(parent);
    box->setObjectName(QStringLiteral("constraint_tag.") + text(member));
    box->setAccessibleName(label);
    box->setPlaceholderText(QString(QChar(0x2014)));
    for (const auto& choice : choices) box->addItem(text(choice.label));
    bind_combo_default(box, 0);
    key = component_key(editor_, name, [this, member] { return hooks_.addresses(member); }, hooks_.changed,
                        hooks_.failed, parent, box);
    row = new ComponentKeyRow(box, key, parent);
    layout->addWidget(row);
    QObject::connect(box, &QComboBox::activated, parent, [this, member, &choices](int index) {
      if (refreshing_ || index < 0 || std::size_t(index) >= choices.size()) return;
      hooks_.edit(member, std::string(choices[std::size_t(index)].name), false);
    });
  };
  combo(axis_, axis_row_, axis_key_, core::kConstraintAxis, core::kConstraintAxisChoices, QStringLiteral("Axis"),
        QStringLiteral("Constraint axis"));
  axis_->setToolTip(QStringLiteral("The object's axis that points at the target or along the curve"));
  combo(distance_mode_, distance_mode_row_, distance_mode_key_, core::kConstraintDistanceMode,
        core::kConstraintDistanceChoices, QStringLiteral("Mode"), QStringLiteral("Distance mode"));
  stabilize_ = std::make_unique<StabilizeControls>(editor_, hooks_, parent, layout);
  for (std::size_t i = 0; i < flags_.size(); ++i) {
    const auto& spec = core::kConstraintTagBooleans[i];
    flags_[i] = new MixedStateCheckBox(text(spec.label), parent, defaults.*spec.member);
    flags_[i]->setObjectName(QStringLiteral("constraint_tag.") + text(spec.id));
    bind_check_default(flags_[i], defaults.*spec.member);
    flag_keys_[i] = component_key(editor_, text(spec.label), [this, i] { return hooks_.addresses(core::kConstraintTagBooleans[i].id); },
                                  hooks_.changed, hooks_.failed, parent, flags_[i]);
    flag_rows_[i] = new ComponentKeyRow(flags_[i], flag_keys_[i], parent);
    layout->addWidget(flag_rows_[i]);
    QObject::connect(flags_[i], &QCheckBox::clicked, parent,
                     [this, i](bool on) { if (!refreshing_) hooks_.edit(core::kConstraintTagBooleans[i].id, on, false); });
  }
  flags_[0]->setToolTip(QStringLiteral("Rotate the object with the curve's direction"));
  for (std::size_t i = 0; i < numbers_.size(); ++i) {
    const auto& spec = core::kConstraintTagNumbers[i];
    const auto label = text(spec.label);
    numbers_[i] = ui::make_numeric_field(label, defaults.*spec.member * spec.display,
                                         {.object_name = QStringLiteral("constraint_tag.") + text(spec.id),
                                          .minimum = spec.minimum * spec.display,
                                          .maximum = spec.maximum * spec.display,
                                          .decimals = spec.decimals,
                                          .step = spec.display == 100 ? 1.0 : spec.maximum <= 30 ? 0.05 : 1.0,
                                          .keyboard_tracking = false},
                                         parent);
    auto* field = numbers_[i]->editor();
    if (!spec.suffix.empty()) field->setSuffix(text(spec.suffix));
    number_keys_[i] = component_key(editor_, label, [this, i] { return hooks_.addresses(core::kConstraintTagNumbers[i].id); },
                                    hooks_.changed, hooks_.failed, numbers_[i], field);
    numbers_[i]->setLeadingWidget(number_keys_[i]);
    layout->addWidget(numbers_[i]);
    QObject::connect(field, &QDoubleSpinBox::valueChanged, parent, [this, i](double value) {
      if (refreshing_ || !hooks_.begin()) return;
      const auto& spec = core::kConstraintTagNumbers[i];
      hooks_.edit(spec.id, value / spec.display, true);
    });
    QObject::connect(field, &QDoubleSpinBox::editingFinished, parent, [this] { hooks_.commit(); });
    field->setEditingCanceledCallback([this] { hooks_.cancel(); });
    if (i > 0 && paired_first(core::kConstraintTagNumbers[i - 1].id))
      pair_property_rows(layout, numbers_[i - 1], numbers_[i]);
  }
  numbers_[13]->setToolTip(QStringLiteral("Where the object sits along the curve; closed curves wrap past 100%"));
  numbers_[15]->setToolTip(QStringLiteral("100% settles without overshoot; lower values bounce"));
  numbers_[16]->setToolTip(QStringLiteral("The farthest the object may trail its own motion (0 = unlimited)"));
  numbers_[17]->setToolTip(QStringLiteral("The largest rotation the object may trail (0 = unlimited)"));
  static_assert(core::kConstraintTagNumbers[13].id == "path.progress" &&
                core::kConstraintTagNumbers[15].id == "spring.damping" &&
                core::kConstraintTagNumbers[17].id == "spring.max_angle");
}

ConstraintKindControls::~ConstraintKindControls() = default;

void ConstraintKindControls::refresh(const std::vector<const core::ConstraintTag*>& tags) {
  stabilize_->refresh(tags);
  refreshing_ = true;
  const auto& first = tags.front()->settings;
  const auto mixed = [&](auto get) {
    return std::ranges::any_of(tags, [&](const auto* tag) { return get(tag->settings) != get(first); });
  };
  const auto& kinds = tags;
  axis_row_->setVisible(!kinds.empty() && all_of_kinds(tags, core::kConstraintAxisKinds));
  axis_->setCurrentIndex(mixed([](const auto& s) { return s.axis; }) ? -1 : int(first.axis));
  axis_key_->refresh();
  distance_mode_row_->setVisible(all_of_kinds(tags, core::constraint_kind_bit(core::ObjectConstraintKind::distance)));
  distance_mode_->setCurrentIndex(mixed([](const auto& s) { return s.distance_mode; }) ? -1 : int(first.distance_mode));
  distance_mode_key_->refresh();
  for (std::size_t i = 0; i < flags_.size(); ++i) {
    const auto& spec = core::kConstraintTagBooleans[i];
    flag_rows_[i]->setVisible(all_of_kinds(tags, spec.kinds));
    const auto member = spec.member;
    flags_[i]->setCheckState(mixed([member](const auto& s) { return s.*member; }) ? Qt::PartiallyChecked
                             : first.*member                                     ? Qt::Checked
                                                                                 : Qt::Unchecked);
    flag_keys_[i]->refresh();
  }
  const bool keep = first.distance_mode == core::ConstraintDistanceMode::keep &&
                    !mixed([](const auto& s) { return s.distance_mode; });
  const bool limit = first.distance_mode == core::ConstraintDistanceMode::limit &&
                     !mixed([](const auto& s) { return s.distance_mode; });
  for (std::size_t i = 0; i < numbers_.size(); ++i) {
    const auto& spec = core::kConstraintTagNumbers[i];
    bool shown = all_of_kinds(tags, core::constraint_kind_bit(spec.kind));
    // Distance shows the kept distance, or the minimum and maximum.
    if (spec.id == "distance.distance") shown = shown && !limit;
    if (spec.id == "distance.minimum" || spec.id == "distance.maximum") shown = shown && !keep;
    numbers_[i]->setVisible(shown);
    if (spec.id == "landmark.distance" && shown) {
      const bool used = std::ranges::any_of(tags, [&](const auto* tag) { return landmark_distance_used(editor_.session.document(), *tag); });
      numbers_[i]->setEnabled(used);
      numbers_[i]->setToolTip(used ? QString{}
                                   : QStringLiteral("Not used: the camera solve has depth, so the landmark has its own 3D position "
                                                    "(Distance applies to a rotation-only solve)"));
    }
    const auto member = spec.member;
    set_numeric_mixed(*numbers_[i]->editor(), mixed([member](const auto& s) { return s.*member; }),
                      first.*member * spec.display);
    number_keys_[i]->refresh();
  }
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
