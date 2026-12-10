#include "rig_bone_influence_controls.hpp"

#include "attribute_group_header.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>

#include <algorithm>

namespace vecto::ui::windows {

RigBoneInfluenceControls::RigBoneInfluenceControls(core::EditorServices& editor, std::function<void()> changed,
                                                   std::function<void()> preview, std::function<void(QString)> failed,
                                                   QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("BoneBindingInfluence"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(4);
  auto* title = new AttributeGroupTitle(QStringLiteral("Binding Influence"), this);
  title->setToolTip(QStringLiteral(
      "How much this Bone moves the artwork of each Weighted or Mesh Rig Binding it drives. "
      "Below 100% its share of the artwork stays at the bind pose."));
  layout->addWidget(title);
  rows_layout_ = new QVBoxLayout;
  rows_layout_->setContentsMargins(0, 0, 0, 0);
  rows_layout_->setSpacing(4);
  layout->addLayout(rows_layout_);
  hide();
}

std::vector<core::Uuid> RigBoneInfluenceControls::selected_bones() const {
  std::vector<core::Uuid> bones;
  const auto& document = editor_.session.document();
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (core::bone_of(document, id)) bones.push_back(id);
  return bones;
}

std::vector<std::pair<core::Uuid, core::Uuid>> RigBoneInfluenceControls::pairs(const core::Uuid& binding) const {
  std::vector<std::pair<core::Uuid, core::Uuid>> result;
  const auto* bend = editor_.session.document().find_bend(binding);
  if (!bend) return result;
  for (const auto& bone : selected_bones())
    if (std::ranges::find(bend->rig_binding.route, bone, &core::RigBindingBone::bone) != bend->rig_binding.route.end())
      result.emplace_back(binding, bone);
  return result;
}

std::vector<core::AnimationPropertyAddress> RigBoneInfluenceControls::addresses(const core::Uuid& binding) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& [owner, bone] : pairs(binding)) result.push_back({owner, core::rig_binding_bone_influence_property(bone)});
  return result;
}

void RigBoneInfluenceControls::rebuild(const std::vector<core::Uuid>& bindings) {
  for (auto& row : rows_) {
    row.field->hide();
    row.field->deleteLater();
  }
  rows_.clear();
  const auto& document = editor_.session.document();
  for (const auto& binding : bindings) {
    // Rows name the bound artwork; the binding itself is usually "Rig Binding".
    const auto artwork = document.parent_of(binding);
    const auto name = QString::fromStdString(std::string(document.name_of(artwork ? *artwork : binding)));
    Row row{binding};
    row.field = make_numeric_field(name, 100,
                                   {.object_name = QStringLiteral("BoneBindingInfluence_") + QString::fromStdString(std::string(binding.text())),
                                    .accessible_name = QStringLiteral("Bone influence on %1").arg(name),
                                    .minimum = 0, .maximum = 100, .decimals = 1, .step = 1,
                                    .keyboard_tracking = false, .suffix = QStringLiteral("%")},
                                   this);
    row.field->setToolTip(QStringLiteral("How much the selected Bones move %1 (%2)")
                              .arg(name, QString::fromStdString(std::string(document.name_of(binding)))));
    auto* field = row.field->editor();
    row.key = component_key(editor_, QStringLiteral("Influence"), [this, binding] { return addresses(binding); },
                            changed_, failed_, row.field, field);
    row.field->setLeadingWidget(row.key);
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, binding](double percent) {
      if (refreshing_ || !gesture_.begin("Bone Influence")) return;
      if (gesture_.check(editor_.drawing_layers.set_rig_bone_influence(pairs(binding), percent / 100))) preview_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (gesture_) gesture_.commit(); });
    field->setEditingCanceledCallback([this] { if (gesture_) gesture_.cancel(); });
    rows_layout_->addWidget(row.field);
    rows_.push_back(row);
  }
}

void RigBoneInfluenceControls::refresh() {
  if (gesture_) return;
  const auto bones = selected_bones();
  std::vector<core::Uuid> bindings;
  // Weighted and Mesh bindings only: Curve Follow keeps its values but does not apply them.
  for (const auto& bend : editor_.session.document().bends())
    if (bend.kind == core::DeformerKind::rig_binding && bend.rig_binding.method != core::RigBindingMethod::curve_follow &&
        std::ranges::any_of(bones, [&](const core::Uuid& bone) {
          return std::ranges::find(bend.rig_binding.route, bone, &core::RigBindingBone::bone) != bend.rig_binding.route.end();
        }))
      bindings.push_back(bend.id);
  if (!std::ranges::equal(bindings, rows_, {}, {}, &Row::binding)) rebuild(bindings);
  refreshing_ = true;
  const auto& shown = editor_.session.displayed_document();
  for (auto& row : rows_) {
    const QSignalBlocker block(row.field->editor());
    show_component_numeric_mixed(*row.field->editor(), shown, addresses(row.binding), 100.0);
    row.key->refresh();
  }
  refreshing_ = false;
  setVisible(!rows_.empty());
}

}  // namespace vecto::ui::windows
