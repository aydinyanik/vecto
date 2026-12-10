#include "slice001_controls.hpp"
#include "rig_bone_influence_controls.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/bone.hpp"

namespace vecto::ui::windows {

void ObjectTypePropertiesPanel::setup_bone_controls(QWidget* parent, QVBoxLayout* layout) {
  const auto row_of = [this](std::string_view id) -> QWidget* {
    const auto found = std::ranges::find(fields_, id, &NumberField::id);
    return found == fields_.end() ? nullptr : found->control;
  };
  const auto pair = [&](std::string_view first, std::string_view second) {
    auto* a = row_of(first);
    auto* b = row_of(second);
    if (a && b) pair_property_rows(layout, a, b);
  };
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Bone"), parent));
  add_number(layout, QStringLiteral("Length"), core::kBoneLength, core::BoneIntent{}.length, 0.001);
  fields_.back().control->editor()->setToolTip(QStringLiteral(
      "Rest length of the bone axis. Structural setup: use Stretch to animate length."));
  const auto toggle = [&](std::string_view id, QString label, bool initial) {
    if (!supports(id)) return;
    auto* box = new MixedStateCheckBox(std::move(label), parent);
    box->setObjectName(QStringLiteral("Object_") + QString::fromUtf8(id.data(), qsizetype(id.size())));
    box->setTristate(true);
    bind_check_default(box, initial);
    auto* key = authored_property_key(editor_, std::string(id), changed_, failed_, box, box);
    layout->addWidget(box);
    bone_toggles_.push_back({std::string(id), box, key});
    connect(box, &QCheckBox::checkStateChanged, this, [this, property = std::string(id)](Qt::CheckState state) {
      if (refreshing_ || state == Qt::PartiallyChecked) return;
      const auto result = editor_.properties.set_properties({{property, state == Qt::Checked}}, "Set Bone Property");
      if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
    });
  };
  const auto number = [&](const auto& spec) {
    add_number(layout, QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size())), spec.id, spec.initial, spec.minimum);
    if (fields_.empty() || fields_.back().id != spec.id) return;
    auto* field = fields_.back().control->editor();
    field->setRange(spec.minimum, spec.maximum);
    field->setSingleStep(spec.step); field->setScrubStep(spec.step);
    field->setScrubModifierSteps(spec.step * .1, spec.step * 10);
  };
  number(core::kBoneNumbers[0]);  // Stretch
  number(core::kBoneNumbers[1]);  // Preserve Area
  number(core::kBoneNumbers[4]);  // Max Width Change
  pair(core::kBoneNumbers[0].id, core::kBoneNumbers[1].id);
  number(*core::bone_number(core::kBoneInFront));
  if (!fields_.empty() && fields_.back().id == core::kBoneInFront)
    fields_.back().control->editor()->setToolTip(QStringLiteral(
        "Mesh overlap depth: positive brings this Bone's artwork forward; negative sends it behind. "
        "Each mirrored Bone has its own depth. Animatable."));
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Limits"), parent));
  toggle(core::kBoneBooleans[0].id, QStringLiteral("Limit Rotation"), false);
  number(core::kBoneNumbers[2]);  // Min Angle
  number(core::kBoneNumbers[3]);  // Max Angle
  pair(core::kBoneNumbers[2].id, core::kBoneNumbers[3].id);
  // The joint at this Bone's base, for artwork bound with Bind to Bones.
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Joint"), parent));
  number(core::kBoneNumbers[5]);  // Joint Sharpness
  number(core::kBoneNumbers[6]);  // Joint Bias
  pair(core::kBoneNumbers[5].id, core::kBoneNumbers[6].id);
  // Per-binding influence of the selected Bones (Weighted Rig Bindings they drive).
  bone_influence_ = new RigBoneInfluenceControls(editor_, changed_, preview_, failed_, parent);
  layout->addWidget(bone_influence_);
  const auto button = [&](QString title, const char* name, auto command, QHBoxLayout* row) {
    auto* b = new QPushButton(std::move(title), parent);
    b->setObjectName(QString::fromLatin1(name));
    row->addWidget(b);
    connect(b, &QPushButton::clicked, this, [this, command] {
      const auto result = (editor_.drawing_layers.*command)();
      if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
    });
    return b;
  };
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Pose"), parent));
  auto* pose = new QHBoxLayout; pose->setSpacing(4); layout->addLayout(pose);
  button(QStringLiteral("Capture Rest"), "BoneCaptureRest", &core::DrawingLayerCommands::capture_bone_rest, pose);
  button(QStringLiteral("Reset Pose"), "BoneResetPose", &core::DrawingLayerCommands::reset_bone_pose, pose);
  pose->addStretch(1);
  // Shares the Objects › Rig › Add IK action: direct with two Bones, else pick mode.
  // The chain is an IK Chain tag on this Bone; its settings live on the tag.
  auto* add = new QPushButton(QStringLiteral("Add IK"), parent);
  add->setObjectName(QStringLiteral("BoneAddIk"));
  add->setToolTip(QStringLiteral("Add an IK Chain tag. With one Bone selected, click the end Bone below it (or a root Bone above it) on the canvas."));
  layout->addWidget(add, 0, Qt::AlignLeft);
  connect(add, &QPushButton::clicked, this, [this] {
    if (add_rig_chain_) add_rig_chain_();
  });
}

std::size_t ObjectTypePropertiesPanel::refresh_bone_controls(const std::vector<core::PropertyDescriptor>& descriptors) {
  std::size_t visible = 0;
  for (const auto& toggle : bone_toggles_) {
    const auto found = std::ranges::find(descriptors, toggle.id, &core::PropertyDescriptor::id);
    const bool available = found != descriptors.end();
    toggle.field->setVisible(available);
    if (!available) continue;
    const QSignalBlocker block(toggle.field);
    const auto* value = found->common_value ? std::get_if<bool>(&*found->common_value) : nullptr;
    toggle.field->setCheckState(found->mixed || !value ? Qt::PartiallyChecked : *value ? Qt::Checked : Qt::Unchecked);
    if (toggle.key) toggle.key->refresh();
    ++visible;
  }
  if (bone_influence_) bone_influence_->refresh();
  return visible;
}
}  // namespace vecto::ui::windows
