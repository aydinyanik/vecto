#include "inspector_refresh.hpp"
#include "constraint_tag_controls.hpp"
#include "track_constraint_controls.hpp"

#include "../numeric_field_factory.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/point_selection_tag.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QToolButton>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
constexpr std::array kChannelMembers{core::kConstraintPositionX, core::kConstraintPositionY, core::kConstraintRotation,
                                     core::kConstraintScaleX, core::kConstraintScaleY};
constexpr std::array kTargetMembers{core::kConstraintWeight, core::kConstraintOffsetX, core::kConstraintOffsetY,
                                    core::kConstraintOffsetRotation, core::kConstraintOffsetScaleX,
                                    core::kConstraintOffsetScaleY};
// Displayed numbers: Strength, weights and scale offsets are percentages.
constexpr std::array kTargetScale{100.0, 1.0, 1.0, 1.0, 100.0, 100.0};
bool channel(const core::ConstraintChannels& channels, std::size_t index) {
  switch (index) {
    case 0: return channels.position_x;
    case 1: return channels.position_y;
    case 2: return channels.rotation;
    case 3: return channels.scale_x;
    default: return channels.scale_y;
  }
}
double target_value(const core::ConstraintTarget& target, std::size_t index) {
  switch (index) {
    case 0: return target.weight;
    case 1: return target.offset_position.x;
    case 2: return target.offset_position.y;
    case 3: return target.offset_rotation;
    case 4: return target.offset_scale.x;
    default: return target.offset_scale.y;
  }
}
}  // namespace

ConstraintTagControls::ConstraintTagControls(core::EditorServices& editor, std::function<void()> changed,
                                             std::function<void(QString)> failed,
                                             std::function<std::optional<core::Uuid>(QPoint)> pick, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)), pick_(std::move(pick)) {
  setObjectName(QStringLiteral("ConstraintTagControls"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  constraint_content_ = new QWidget(this);
  auto* layout = new QVBoxLayout(constraint_content_);
  layout->setContentsMargins(4, 4, 4, 4);
  layout->setAlignment(Qt::AlignTop);
  tag_basic_ = std::make_unique<TagBasicControls>(editor_, changed_, failed_, this);
  outer->addWidget(tag_basic_->material_page());
  outer->addWidget(constraint_content_);
  const core::ConstraintTag defaults;
  add_number(layout, strength_, strength_key_, QStringLiteral("Strength"), QStringLiteral("constraint_tag.strength"),
             defaults.strength * 100, 0, 100, 1, [this] { return tag_addresses(core::kConstraintStrength); },
             [this](double value) { edit_tags(core::kConstraintStrength, value / 100, true); }, this);
  strength_->editor()->setSuffix(QStringLiteral("%"));
  space_ = new QComboBox(this);
  space_->setObjectName(QStringLiteral("constraint_tag.space"));
  space_->setAccessibleName(QStringLiteral("Constraint space"));
  space_->setPlaceholderText(QString(QChar(0x2014)));
  space_->addItems({QStringLiteral("World space"), QStringLiteral("Local space")});
  bind_combo_default(space_, 0);
  space_key_ = component_key(editor_, QStringLiteral("Space"), [this] { return tag_addresses(core::kConstraintSpace); },
                             changed_, failed_, this, space_);
  space_row_ = new ComponentKeyRow(space_, space_key_, this);
  layout->addWidget(space_row_);
  connect(space_, &QComboBox::activated, this, [this](int index) {
    edit_tags(core::kConstraintSpace,
              std::string(core::object_constraint_space_name(index ? core::ObjectConstraintSpace::local
                                                                   : core::ObjectConstraintSpace::world)));
  });
  static constexpr std::array labels{"Position X", "Position Y", "Rotation", "Scale X", "Scale Y"};
  auto& rows = channel_rows_;
  for (std::size_t i = 0; i < channels_.size(); ++i) {
    channels_[i] = new MixedStateCheckBox(QString::fromLatin1(labels[i]), this, true);
    channels_[i]->setObjectName(QStringLiteral("constraint_tag.") + QString::fromUtf8(kChannelMembers[i].data()));
    bind_check_default(channels_[i], true);
    channel_keys_[i] = component_key(editor_, QString::fromLatin1(labels[i]),
                                     [this, i] { return tag_addresses(kChannelMembers[i]); }, changed_, failed_, this,
                                     channels_[i]);
    rows[i] = new ComponentKeyRow(channels_[i], channel_keys_[i], this);
    layout->addWidget(rows[i]);
    connect(channels_[i], &QCheckBox::clicked, this, [this, i](bool on) { edit_tags(kChannelMembers[i], on); });
  }
  pair_property_rows(layout, rows[0], rows[1]);
  pair_property_rows(layout, rows[3], rows[4]);
  // A Spring Chain's End Bone, sampled like any target.
  chain_end_ = new ObjectReferencePicker({[this](std::optional<core::Uuid> bone) {
        const auto tags = editor_.constraints.selected_tags();
        if (refreshing_ || tags.size() != 1) return;
        report(editor_.constraints.set_chain_end(tags.front(), bone.value_or(core::Uuid{})));
        refresh();
      },
      [this](const core::Uuid& id) {
        return QString::fromStdString(std::string(editor_.session.displayed_document().name_of(id)));
      },
      pick_, {}, {}}, this);
  chain_end_->setObjectName(QStringLiteral("constraint_tag.chain.end_bone"));
  chain_end_->setLabels(QStringLiteral("End Bone"), QStringLiteral("Root Bone only"),
                        QStringLiteral("Pick the last Bone of the chain, or drop it here"), QStringLiteral("Simulate the root Bone alone"));
  layout->addWidget(chain_end_);
  settings_ = std::make_unique<ConstraintKindControls>(
      editor_,
      ConstraintKindControls::Hooks{[this](std::string_view member) { return tag_addresses(member); },
                                    [this](std::string_view member, core::PropertyValue value, bool streaming) {
                                      edit_tags(member, std::move(value), streaming);
                                    },
                                    [this] { return begin(); }, [this] { gesture_.commit(); },
                                    [this] { gesture_.cancel(); }, changed_, failed_},
      this, layout);
  poses_ = new RigPoseControls(
      editor_,
      ConstraintKindControls::Hooks{[this](std::string_view member) { return tag_addresses(member); },
                                    [this](std::string_view member, core::PropertyValue value, bool streaming) {
                                      edit_tags(member, std::move(value), streaming);
                                    },
                                    [this] { return begin(); }, [this] { gesture_.commit(); },
                                    [this] { gesture_.cancel(); }, changed_, failed_},
      this);
  layout->addWidget(poses_);
  setup_ik(layout);
  problem_ = new QLabel(this);
  problem_->setObjectName(QStringLiteral("constraint_tag.problem"));
  problem_->setWordWrap(true);
  layout->addWidget(problem_);
  targets_box_ = new QWidget(this);
  targets_layout_ = new QVBoxLayout(targets_box_);
  targets_layout_->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(targets_box_);
  follow_space_row_ = new QWidget(this);
  auto* follow_layout = new QHBoxLayout(follow_space_row_);
  follow_layout->setContentsMargins(0, 0, 0, 0);
  auto* follow_label = new QLabel(QStringLiteral("Follows"), follow_space_row_);
  follow_space_ = new QComboBox(follow_space_row_);
  follow_space_->setObjectName(QStringLiteral("constraint_tag.follow_space"));
  follow_space_->setAccessibleName(QStringLiteral("Space followed"));
  follow_space_->setToolTip(QStringLiteral("Switch what the object follows without a jump. While animating, the switch "
                                           "keys this frame and the frame before keeps the previous space."));
  follow_space_->setPlaceholderText(QStringLiteral("Blend"));
  follow_label->setBuddy(follow_space_);
  follow_layout->addWidget(follow_label);
  follow_layout->addWidget(follow_space_, 1);
  layout->addWidget(follow_space_row_);
  connect(follow_space_, &QComboBox::activated, this, [this](int index) {
    const auto tags = editor_.constraints.selected_tags();
    if (refreshing_ || tags.size() != 1 || index < 0) return;
    report(editor_.constraints.switch_space(tags.front(), core::Uuid{follow_space_->itemData(index).toString().toStdString()}));
    refresh();
  });
  auto* buttons = new QHBoxLayout;
  add_target_ = new QPushButton(QStringLiteral("Add Target"), this);
  add_target_->setObjectName(QStringLiteral("constraint_tag.add_target"));
  set_offset_ = new QPushButton(QStringLiteral("Set Offset"), this);
  set_offset_->setObjectName(QStringLiteral("constraint_tag.set_offset"));
  reset_offset_ = new QPushButton(QStringLiteral("Reset Offset"), this);
  reset_offset_->setObjectName(QStringLiteral("constraint_tag.reset_offset"));
  for (auto* button : {add_target_, set_offset_, reset_offset_}) buttons->addWidget(button);
  layout->addLayout(buttons);
  connect(add_target_, &QPushButton::clicked, this, [this] {
    const auto tags = editor_.constraints.selected_tags();
    if (tags.size() == 1) report(editor_.constraints.add_target(tags.front(), {}));
    refresh();
  });
  connect(set_offset_, &QPushButton::clicked, this, [this] {
    report(editor_.constraints.set_offsets(editor_.constraints.selected_tags()));
    refresh();
  });
  connect(reset_offset_, &QPushButton::clicked, this, [this] {
    report(editor_.constraints.reset_offsets(editor_.constraints.selected_tags()));
    refresh();
  });
  // Switching captures the pose first, so it holds; each is one undo step.
  switch_box_ = new QWidget(this);
  auto* switches = new QHBoxLayout(switch_box_);
  switches->setContentsMargins(0, 0, 0, 0);
  for (const bool on : {false, true}) {
    auto* button = new QPushButton(on ? QStringLiteral("Switch to Constraint") : QStringLiteral("Switch to Direct"), switch_box_);
    button->setObjectName(on ? QStringLiteral("constraint_tag.switch_on") : QStringLiteral("constraint_tag.switch_off"));
    button->setToolTip(on ? QStringLiteral("Capture offsets that hold the current pose, then set Strength to 100%")
                          : QStringLiteral("Match the object's own transform to the current pose, then set Strength to 0%"));
    switches->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, on] {
      report(editor_.constraints.switch_tags(editor_.constraints.selected_tags(), on));
      refresh();
    });
  }
  layout->addWidget(switch_box_);
}

// IK Chain settings: targets, reach and stretch, and the FK / IK switches.
void ConstraintTagControls::setup_ik(QVBoxLayout* layout) {
  ik_box_ = new QWidget(this);
  ik_box_->setObjectName(QStringLiteral("ConstraintTagIkControls"));
  auto* box = new QVBoxLayout(ik_box_);
  box->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(ik_box_);
  const auto picker = [this](bool bend) {
    auto* picker = new ObjectReferencePicker({[this, bend](std::optional<core::Uuid> object) {
          const auto tags = editor_.constraints.selected_tags();
          if (refreshing_ || tags.size() != 1) return;
          report(editor_.constraints.set_ik_target(tags.front(), bend, object.value_or(core::Uuid{})));
          refresh();
        },
        [this](const core::Uuid& id) {
          return QString::fromStdString(std::string(editor_.session.displayed_document().name_of(id)));
        },
        pick_, {}, {}}, ik_box_);
    picker->setObjectName(bend ? QStringLiteral("constraint_tag.ik.bend_target") : QStringLiteral("constraint_tag.ik.end_target"));
    picker->setLabels(bend ? QStringLiteral("Bend Target") : QStringLiteral("End Target"),
                      bend ? QStringLiteral("Rest pose bend") : QStringLiteral("Pick a target"),
                      bend ? QStringLiteral("Pick the object the chain bends toward, or drop it here")
                           : QStringLiteral("Pick the object the chain tip reaches for, or drop it here"),
                      QStringLiteral("Clear the target"));
    // Create makes the target Null where it belongs: a Bend Target beside the elbow,
    // never on it, so the chain cannot pop to the other side.
    picker->setCreate([this, bend] {
          const auto tags = editor_.constraints.selected_tags();
          if (tags.size() != 1) return;
          report(editor_.drawing_layers.create_ik_target(tags.front(), bend));
          refresh();
        },
        bend ? QStringLiteral("Create a Bend Target Null beside the elbow, on the side the chain bends to")
             : QStringLiteral("Create an End Target Null on the chain tip"));
    return picker;
  };
  ik_end_target_ = picker(false);
  box->addWidget(ik_end_target_);
  ik_bend_target_ = picker(true);
  box->addWidget(ik_bend_target_);
  const auto flag = [this, box](std::size_t i) {
    const auto& spec = core::kIkChainBooleans[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    ik_flags_[i] = new MixedStateCheckBox(label, ik_box_, false);
    ik_flags_[i]->setObjectName(QStringLiteral("constraint_tag.") + QString::fromUtf8(spec.id.data(), qsizetype(spec.id.size())));
    bind_check_default(ik_flags_[i], false);
    ik_flag_keys_[i] = component_key(editor_, label, [this, i] { return tag_addresses(core::kIkChainBooleans[i].id); },
                                     changed_, failed_, ik_box_, ik_flags_[i]);
    box->addWidget(new ComponentKeyRow(ik_flags_[i], ik_flag_keys_[i], ik_box_));
    connect(ik_flags_[i], &QCheckBox::clicked, this, [this, i](bool on) { edit_tags(core::kIkChainBooleans[i].id, on); });
  };
  // Reach, stretch factors, shares and the follow amount show as percentages; the end offset in degrees.
  for (std::size_t i = 0; i < ik_numbers_.size(); ++i) {
    const auto& spec = core::kIkChainNumbers[i];
    if (spec.id == "ik.max_stretch") flag(0);  // Stretch to Reach
    if (spec.id == "ik.end_follow") flag(1);    // Flip Bend, before the end-rotation rows
    add_number(box, ik_numbers_[i], ik_number_keys_[i], QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size())),
               QStringLiteral("constraint_tag.") + QString::fromUtf8(spec.id.data(), qsizetype(spec.id.size())),
               spec.initial * spec.display, spec.minimum * spec.display, spec.maximum * spec.display, 1,
               [this, i] { return tag_addresses(core::kIkChainNumbers[i].id); },
               [this, i](double value) { edit_tags(core::kIkChainNumbers[i].id, value / core::kIkChainNumbers[i].display, true); },
               ik_box_);
    ik_numbers_[i]->editor()->setSuffix(QString::fromUtf8(spec.suffix.data(), qsizetype(spec.suffix.size())));
  }
  // Switching matches the side switched to first, so the pose holds; each is one undo step.
  auto* modes = new QHBoxLayout;
  for (const bool target : {false, true}) {
    auto* button = new QPushButton(target ? QStringLiteral("Switch to IK") : QStringLiteral("Switch to FK"), ik_box_);
    button->setObjectName(target ? QStringLiteral("constraint_tag.ik.switch_target") : QStringLiteral("constraint_tag.ik.switch_direct"));
    button->setToolTip(target ? QStringLiteral("Move the targets to the FK pose, then set Strength to 100%")
                              : QStringLiteral("Match the FK pose to the IK pose, then set Strength to 0%"));
    modes->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, target] {
      report(editor_.drawing_layers.switch_rig_chain(target));
      refresh();
    });
  }
  box->addLayout(modes);
  ik_status_ = new QLabel(ik_box_);
  ik_status_->setObjectName(QStringLiteral("constraint_tag.ik.status"));
  ik_status_->setWordWrap(true);
  box->addWidget(ik_status_);
}

void ConstraintTagControls::refresh_ik(const std::vector<const core::ConstraintTag*>& tags) {
  const auto& first = *tags.front();
  const bool single = tags.size() == 1;
  const auto& document = editor_.session.displayed_document();
  const auto reference = [&](const core::Uuid& id) {
    return id.empty() || !document.contains_node(id) ? std::nullopt : std::optional{id};
  };
  ik_end_target_->setReference(single ? reference(first.ik.end_target) : std::nullopt);
  ik_bend_target_->setReference(single ? reference(first.ik.bend_target) : std::nullopt);
  ik_end_target_->setEnabled(single);
  ik_bend_target_->setEnabled(single);
  const auto mixed = [&](auto get) {
    return std::ranges::any_of(tags, [&](const auto* tag) { return get(tag->ik) != get(first.ik); });
  };
  for (std::size_t i = 0; i < ik_numbers_.size(); ++i) {
    const auto member = core::kIkChainNumbers[i].member;
    set_numeric_mixed(*ik_numbers_[i]->editor(), mixed([member](const auto& ik) { return ik.*member; }),
                      first.ik.*member * core::kIkChainNumbers[i].display);
    ik_number_keys_[i]->refresh();
  }
  for (std::size_t i = 0; i < ik_flags_.size(); ++i) {
    const auto member = core::kIkChainBooleans[i].member;
    ik_flags_[i]->setCheckState(mixed([member](const auto& ik) { return ik.*member; }) ? Qt::PartiallyChecked
                                : first.ik.*member                                    ? Qt::Checked
                                                                                      : Qt::Unchecked);
    ik_flag_keys_[i]->refresh();
  }
  QString status;
  if (single)
    if (const auto* chain = core::rig_chain_state(editor_.frame.rig_chains(), first.id); chain && chain->problem.empty())
      status = chain->direct ? QStringLiteral("FK pose (IK off)")
             : chain->residual > 0.01 ? QStringLiteral("Out of reach by %1 px").arg(chain->residual, 0, 'f', 1)
             : QStringLiteral("Target reached");
  ik_status_->setText(status);
  ik_status_->setVisible(!status.isEmpty());
}

void ConstraintTagControls::add_number(QBoxLayout* layout, ui::NumericField*& row, AnimationKeyButton*& key, QString label,
                                       QString name, double default_value, double minimum, double maximum, int decimals,
                                       std::function<std::vector<core::AnimationPropertyAddress>()> addresses,
                                       std::function<void(double)> edit, QWidget* parent) {
  row = ui::make_numeric_field(label, default_value,
                               {.object_name = std::move(name), .minimum = minimum, .maximum = maximum,
                                .decimals = decimals, .step = 1, .keyboard_tracking = false},
                               parent);
  auto* field = row->editor();
  key = component_key(editor_, label, std::move(addresses), changed_, failed_, row, field);
  row->setLeadingWidget(key);
  layout->addWidget(row);
  connect(field, &QDoubleSpinBox::valueChanged, this, [this, edit = std::move(edit)](double value) {
    if (refreshing_ || !begin()) return;
    edit(value);
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
}

std::vector<const core::ConstraintTag*> ConstraintTagControls::shown_tags() const {
  std::vector<const core::ConstraintTag*> tags;
  const auto& shown = editor_.session.displayed_document();
  for (const auto& id : editor_.constraints.selected_tags())
    if (const auto* tag = shown.object_constraints.tag(id)) tags.push_back(tag);
  return tags;
}

std::vector<core::AnimationPropertyAddress> ConstraintTagControls::tag_addresses(std::string_view member) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto& document = editor_.session.document();
  for (const auto& id : editor_.constraints.selected_tags())
    if (const auto owner = document.object_constraints.owner_of_tag(id))
      result.push_back({*owner, core::constraint_tag_address(id, member)});
  return result;
}

std::vector<core::AnimationPropertyAddress> ConstraintTagControls::target_addresses(const core::Uuid& entry,
                                                                                    std::string_view member) const {
  const auto tags = editor_.constraints.selected_tags();
  if (tags.size() != 1) return {};
  const auto owner = editor_.session.document().object_constraints.owner_of_tag(tags.front());
  if (!owner) return {};
  return {{*owner, core::constraint_target_address(tags.front(), entry, member)}};
}

void ConstraintTagControls::edit_tags(std::string_view member, core::PropertyValue value, bool streaming) {
  if (refreshing_) return;
  std::vector<core::PropertyEdit> edits;
  for (const auto& address : tag_addresses(member)) edits.push_back({address.property, value});
  if (edits.empty()) return;
  report(editor_.constraints.edit_properties(edits));
  if (!streaming) refresh();
}

void ConstraintTagControls::edit_target(const core::Uuid& entry, std::string_view member, double value) {
  std::vector<core::PropertyEdit> edits;
  for (const auto& address : target_addresses(entry, member)) edits.push_back({address.property, value});
  if (!edits.empty()) report(editor_.constraints.edit_properties(edits));
}

void ConstraintTagControls::rebuild_targets(const core::ConstraintTag& tag) {
  for (auto& row : targets_) row.box->deleteLater();
  targets_.clear();
  static constexpr std::array labels{"Weight", "Offset X", "Offset Y", "Offset Rotation", "Offset Scale X",
                                     "Offset Scale Y"};
  const core::ConstraintTarget defaults;
  for (std::size_t index = 0; index < tag.targets.size(); ++index) {
    TargetRow row;
    row.entry = tag.targets[index].id;
    row.box = new QWidget(targets_box_);
    auto* box = new QVBoxLayout(row.box);
    box->setContentsMargins(0, 6, 0, 0);
    auto* header = new QHBoxLayout;
    const auto entry = row.entry;
    // The shared object sampler: eyedropper on the canvas or Object Manager, or drop a row.
    row.object = new ObjectReferencePicker({[this, entry](std::optional<core::Uuid> object) {
          const auto tags = editor_.constraints.selected_tags();
          if (refreshing_ || tags.size() != 1) return;
          report(editor_.constraints.set_target(tags.front(), entry, object.value_or(core::Uuid{})));
          refresh();
        },
        [this](const core::Uuid& id) {
          return QString::fromStdString(std::string(editor_.session.displayed_document().name_of(id)));
        },
        pick_, {}, {}}, row.box);
    row.object->setObjectName(QStringLiteral("constraint_tag.target"));
    row.object->setLabels(QStringLiteral("Target %1").arg(index + 1), QStringLiteral("Pick a target"),
        QStringLiteral("Pick the object to follow on the canvas or in the Object Manager, or drop it here"),
        QStringLiteral("Clear the target"));
    // Path Follow and Attach follow curves; the other kinds can start from a new Null.
    if (tag.kind != core::ObjectConstraintKind::path_follow && tag.kind != core::ObjectConstraintKind::attach)
      row.object->setCreate([this, entry] {
            const auto tags = editor_.constraints.selected_tags();
            if (tags.size() != 1) return;
            report(editor_.constraints.create_target(tags.front(), entry));
            refresh();
          },
          QStringLiteral("Create a Null for this target where the object is (ahead of it for Aim and Distance)"));
    header->addWidget(row.object, 1);
    if (core::constraint_kind_follows_tracks(tag.kind)) {  // follows a track, not an object
      row.object->hide();
      row.track = make_track_target_picker(editor_, entry, row.box, [this](const core::ActionResult& result) { report(result); refresh(); });
      header->insertWidget(0, row.track, 1);
    }
    auto* only = new QToolButton(row.box);
    only->setObjectName(QStringLiteral("constraint_tag.switch_target"));
    set_icon_button(only, u"pin", QStringLiteral("Follow only this target, keeping the object where it is"), {16, 16});
    header->addWidget(only);
    connect(only, &QToolButton::clicked, this, [this, entry] {
      const auto tags = editor_.constraints.selected_tags();
      if (tags.size() == 1) report(editor_.constraints.switch_target(tags.front(), entry));
      refresh();
    });
    auto* remove = new QToolButton(row.box);
    remove->setObjectName(QStringLiteral("constraint_tag.remove_target"));
    set_icon_button(remove, u"trash-2", QStringLiteral("Remove this target and its weight and offset animation"), {16, 16});
    header->addWidget(remove);
    box->addLayout(header);
    // E.g. a simulated target followed one physics step behind (constraint pass notes).
    row.note = new QLabel(row.box);
    row.note->setObjectName(QStringLiteral("constraint_tag.target.note"));
    row.note->setWordWrap(true);
    row.note->setVisible(false);
    box->addWidget(row.note);
    // Attach: pin to a Point Selection of the target curve instead of its nearest point.
    row.selection = new QComboBox(row.box);
    row.selection->setObjectName(QStringLiteral("constraint_tag.target.selection"));
    row.selection->setAccessibleName(QStringLiteral("Attach point"));
    row.selection->setToolTip(QStringLiteral("Pin to the nearest curve point, or to the centroid of a Point Selection"));
    box->addWidget(row.selection);
    connect(row.selection, &QComboBox::activated, this, [this, entry, combo = row.selection](int index) {
      const auto tags = editor_.constraints.selected_tags();
      if (refreshing_ || tags.size() != 1 || index < 0) return;
      report(editor_.constraints.set_target_selection(tags.front(), entry,
                                                      core::Uuid{combo->itemData(index).toString().toStdString()}));
      refresh();
    });
    connect(remove, &QToolButton::clicked, this, [this, entry] {
      const auto tags = editor_.constraints.selected_tags();
      if (tags.size() == 1) report(editor_.constraints.remove_target(tags.front(), entry));
      refresh();
    });
    for (std::size_t i = 0; i < row.numbers.size(); ++i) {
      const bool percent = kTargetScale[i] != 1.0;
      const double minimum = i == 0 ? 0 : -1e6, maximum = i == 0 ? core::kConstraintMaxWeight * 100 : 1e6;
      add_number(box, row.numbers[i], row.keys[i], QString::fromLatin1(labels[i]),
                 QStringLiteral("constraint_tag.target.") + QString::fromUtf8(kTargetMembers[i].data()),
                 target_value(defaults, i) * kTargetScale[i], minimum, maximum, percent ? 1 : 2,
                 [this, entry, i] { return target_addresses(entry, kTargetMembers[i]); },
                 [this, entry, i](double value) { edit_target(entry, kTargetMembers[i], value / kTargetScale[i]); },
                 row.box);
      if (percent) row.numbers[i]->editor()->setSuffix(QStringLiteral("%"));
      if (i == 3) row.numbers[i]->editor()->setSuffix(QStringLiteral("°"));
    }
    pair_property_rows(box, row.numbers[1], row.numbers[2]);
    pair_property_rows(box, row.numbers[4], row.numbers[5]);
    targets_layout_->addWidget(row.box);
    targets_.push_back(row);
  }
}

void ConstraintTagControls::refresh_targets(const core::ConstraintTag& tag) {
  const bool same = targets_.size() == tag.targets.size() &&
      std::ranges::equal(targets_, tag.targets, [](const auto& row, const auto& target) { return row.entry == target.id; });
  if (!same) rebuild_targets(tag);
  const auto& document = editor_.session.displayed_document();
  for (std::size_t index = 0; index < targets_.size(); ++index) {
    const auto& target = tag.targets[index];
    auto& row = targets_[index];
    row.object->setReference(target.object.empty() ? std::nullopt : std::optional{target.object});
    if (!target.object.empty() && !document.contains_node(target.object)) row.object->setReference(std::nullopt);
    if (row.track) refresh_track_target_picker(*row.track, document, target);
    QString note;
    if (const auto* state = core::constraint_tag_state(editor_.frame.constraint_tags(), tag.id))
      for (const auto& shown : state->targets)
        if (shown.target == target.id) note = QString::fromStdString(shown.note);
    row.note->setText(note);
    row.note->setVisible(!note.isEmpty());
    // Offsets each kind reads: Aim the rotation, curves the position and rotation in
    // the curve's frame, Distance none (its distance is a tag setting).
    using enum core::ObjectConstraintKind;
    for (std::size_t i = 0; i < row.numbers.size(); ++i) {
      set_numeric_mixed(*row.numbers[i]->editor(), false, target_value(target, i) * kTargetScale[i]);
      row.keys[i]->refresh();
      const bool shown = i == 0 || tag.kind == transform || tag.kind == core::ObjectConstraintKind::parent || tag.kind == track ||
                         (tag.kind == aim && i == 3) || ((tag.kind == path_follow || tag.kind == attach) && i <= 3);
      row.numbers[i]->setVisible(shown);
    }
    row.numbers[1]->setToolTip(tag.kind == path_follow || tag.kind == attach ? QStringLiteral("Along the curve") : QString{});
    row.numbers[2]->setToolTip(tag.kind == path_follow || tag.kind == attach ? QStringLiteral("Across the curve") : QString{});
    row.selection->setVisible(tag.kind == attach);
    if (tag.kind == attach) refresh_selection(row, target);
  }
}

void ConstraintTagControls::refresh_selection(TargetRow& row, const core::ConstraintTarget& target) {
  const auto& document = editor_.session.displayed_document();
  row.selection->clear();
  row.selection->addItem(QStringLiteral("Nearest Point"), QString{});
  if (const auto* path = target.object.empty() ? nullptr : document.find_path(target.object))
    for (const auto& set : path->point_selection_tags)
      row.selection->addItem(QString::fromStdString(set.name), QString::fromStdString(set.id.text()));
  const auto index = row.selection->findData(QString::fromStdString(target.selection.text()));
  if (index < 0 && !target.selection.empty()) {
    // A deleted Point Selection stays referenced until another is picked; the pass reports it.
    row.selection->addItem(QStringLiteral("Missing Point Selection"), QString::fromStdString(target.selection.text()));
    row.selection->setCurrentIndex(row.selection->count() - 1);
  } else {
    row.selection->setCurrentIndex(std::max(index, 0));
  }
  row.selection->setEnabled(row.selection->count() > 1 || !target.selection.empty());
}

void ConstraintTagControls::refresh() {
  if (gesture_) return;
  const auto tags = shown_tags();
  tag_basic_->refresh();
  const bool material = tag_basic_->has_materials();
  constraint_content_->setVisible(!material);
  tag_basic_->material_page()->setVisible(tag_basic_->only_materials());
  setEnabled(!editor_.constraints.selected_tags().empty());
  if (material || tags.empty()) return;
  refreshing_ = true;
  const auto& first = *tags.front();
  const auto mixed = [&](auto get) {
    return std::ranges::any_of(tags, [&](const auto* tag) { return get(*tag) != get(first); });
  };
  const bool single = tags.size() == 1;
  const auto all = [&](auto... kinds) {
    return std::ranges::all_of(tags, [&](const auto* tag) { return ((tag->kind == kinds) || ...); });
  };
  using enum core::ObjectConstraintKind;
  const bool parents = all(core::ObjectConstraintKind::parent);
  // Space applies to Transform, Limit and Spring Chain; a mixed selection shows what every tag shares.
  const bool spaced = all(transform, limit, spring_chain, track);
  const bool targeted = std::ranges::all_of(tags, [](const auto* tag) { return core::constraint_kind_has_targets(tag->kind); });
  // Channel masks: every channel for copying and limiting kinds, position and rotation on curves.
  const bool all_channels = all(transform, core::ObjectConstraintKind::parent, limit, spring, delay, track, stabilize);
  const bool curve_channels = all_channels || all(transform, core::ObjectConstraintKind::parent, limit, spring, delay,
                                                  path_follow, attach);
  const bool ik = std::ranges::all_of(tags, [](const auto* tag) { return tag->kind == core::ObjectConstraintKind::ik_chain; });
  const bool any_ik = ik || std::ranges::any_of(tags, [](const auto* tag) { return tag->kind == core::ObjectConstraintKind::ik_chain; });
  const bool chains = all(spring_chain);
  const bool any_chain = any_ik || std::ranges::any_of(tags, [](const auto* tag) { return tag->kind == spring_chain; });
  const bool posing = all(core::ObjectConstraintKind::poses);
  set_numeric_mixed(*strength_->editor(), mixed([](const auto& tag) { return tag.strength; }), first.strength * 100);
  space_row_->setVisible(spaced);
  space_->setCurrentIndex(mixed([](const auto& tag) { return tag.space; }) ? -1 : int(first.space));
  for (std::size_t i = 0; i < channel_rows_.size(); ++i) channel_rows_[i]->setVisible(i < 3 ? curve_channels : all_channels);
  settings_->refresh(tags);
  ik_box_->setVisible(ik);
  if (ik) refresh_ik(tags);
  chain_end_->setVisible(chains);
  poses_->setVisible(single && posing);
  if (single && posing) poses_->refresh(first);
  if (chains) {
    const auto& end = first.ik.end_bone;
    const auto& document = editor_.session.displayed_document();
    chain_end_->setReference(single && !end.empty() && document.contains_node(end) ? std::optional{end} : std::nullopt);
    chain_end_->setEnabled(single);
  }
  strength_->setToolTip(any_ik ? QStringLiteral("Blend from the FK pose (0%) to the IK pose (100%)")
                        : posing ? QStringLiteral("Overall mix of the poses over the rig's own values")
                                 : QString{});
  for (std::size_t i = 0; i < channels_.size(); ++i) {
    const auto value = [i](const auto& tag) { return channel(tag.channels, i); };
    channels_[i]->setCheckState(mixed(value) ? Qt::PartiallyChecked : value(first) ? Qt::Checked : Qt::Unchecked);
    channel_keys_[i]->refresh();
  }
  strength_key_->refresh();
  space_key_->refresh();
  QString problem, note;
  for (const auto& state : editor_.frame.constraint_tags())
    if (std::ranges::any_of(tags, [&](const auto* tag) { return tag->id == state.tag; })) {
      if (!state.problem.empty()) problem = QStringLiteral("⚠ ") + QString::fromStdString(state.problem);
      else if (!state.note.empty()) note = QString::fromStdString(state.note);
    }
  if (problem.isEmpty()) problem = note;
  problem_->setText(problem);
  problem_->setVisible(!problem.isEmpty());
  targets_box_->setVisible(single && targeted);
  follow_space_row_->setVisible(single && parents);
  if (single && parents) {
    const QSignalBlocker block(follow_space_);
    follow_space_->clear();
    follow_space_->addItem(QStringLiteral("Own parent"), QString{});
    const auto& document = editor_.session.displayed_document();
    for (const auto& target : first.targets)
      if (!target.object.empty() && document.contains_node(target.object))
      {
        const auto name = document.name_of(target.object);
        follow_space_->addItem(QString::fromUtf8(name.data(), qsizetype(name.size())), QString::fromStdString(target.id.text()));
      }
    const auto followed = editor_.constraints.space(first.id);
    follow_space_->setCurrentIndex(followed.blended ? -1 : follow_space_->findData(QString::fromStdString(followed.target.value_or(core::Uuid{}).text())));
  }
  add_target_->setVisible(single && targeted);
  // Offsets exist on targeted kinds; Distance's Set Offset keeps the current distance.
  set_offset_->setVisible(targeted && !all(stabilize));
  reset_offset_->setVisible(targeted && !all(distance, stabilize));
  switch_box_->setVisible(!any_chain && !posing);
  if (single && targeted) refresh_targets(first);
  set_offset_->setToolTip(parents ? QStringLiteral("Keep the object where it is: capture its pose relative to each target")
                          : all(distance) ? QStringLiteral("Keep the current distance to the targets")
                          : all(track) ? QStringLiteral("Keep the object where it is: capture its offset from each track's attach point")
                          : all(aim, path_follow, attach)
                              ? QStringLiteral("Keep the object where it is: offset it from each target's aim or curve point")
                              : QStringLiteral("Keep the object where it is: offset each target's copied channels"));
  refreshing_ = false;
}

bool ConstraintTagControls::begin() { return gesture_.begin("Constraint Attributes"); }

void ConstraintTagControls::report(const core::ActionResult& result) {
  if (!result.ok && !result.message.empty()) failed_(QString::fromStdString(result.message));
  changed_();
}

}  // namespace vecto::ui::windows
