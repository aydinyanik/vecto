#include "lens_flare_occlusion_controls.hpp"
#include "attribute_help.hpp"
#include "field_target_options.hpp"
#include "menu_button.hpp"
#include "ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
QWidget* labelled(const QString& caption, QWidget* field, QWidget* parent) {
  auto* row = new QWidget(parent);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  auto* label = new QLabel(caption, row);
  label->setBuddy(field);
  layout->addWidget(label);
  layout->addWidget(field, 1);
  return row;
}
} // namespace

LensFlareOcclusionControls::LensFlareOcclusionControls(core::EditorServices& editor, Host host, QWidget* parent)
    : editor_(editor), host_(std::move(host)) {
  root_ = new QWidget(parent);
  root_->setObjectName(QStringLiteral("LensFlareOcclusion"));
  auto* layout = new QVBoxLayout(root_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  build_fields_row();
  auto* caption = new QLabel(QStringLiteral("Mask Objects"), root_);
  caption->setObjectName(QStringLiteral("LensFlareMaskOccludersCaption"));
  layout->addWidget(caption);
}

std::vector<core::AnimationPropertyAddress> LensFlareOcclusionControls::slot_addresses(const core::Uuid& slot) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& target : host_.targets())
    if (std::ranges::find(target.occluders, slot, &core::LensFlareOccluder::id) != target.occluders.end())
      result.push_back({target.selection.definition,
                        core::effect_animation_property(target.selection.effect, core::lens_flare_occluder_field(slot))});
  return result;
}

// Field occluders: the FX's Field layers. Add Field creates a Field from the shared
// catalog as a child layer of every selected FX (the Field button's command);
// the layer list itself stays the shared Fields tab, revealed by Show.
void LensFlareOcclusionControls::build_fields_row() {
  auto* row = new QWidget(root_);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  field_summary_ = new QLabel(row);
  field_summary_->setObjectName(QStringLiteral("LensFlareFieldOccluders"));
  bind_attribute_help(field_summary_, QStringLiteral("effect.item.lens_flare.field_occluders"));
  layout->addWidget(new QLabel(QStringLiteral("Fields"), row));
  layout->addWidget(field_summary_, 1);
  show_fields_ = new QToolButton(row);
  show_fields_->setObjectName(QStringLiteral("LensFlareShowFieldOccluders"));
  set_icon_button(show_fields_, u"shapes", QStringLiteral("Show Field Occluders"), {16, 16});
  bind_attribute_help(show_fields_, QStringLiteral("effect.item.lens_flare.show_field_occluders"));
  QObject::connect(show_fields_, &QToolButton::clicked, root_, [this] { show_fields(); });
  layout->addWidget(show_fields_);
  auto* add = new MenuButton(row);
  add->setText(QStringLiteral("Add Field"));
  add->setObjectName(QStringLiteral("LensFlareAddFieldOccluder"));
  bind_attribute_help(add, QStringLiteral("effect.item.lens_flare.add_field_occluder"));
  auto* menu = new QMenu(add);
  // Filled each time it opens: the controls are built before an FX is targeted,
  // and the accepted Field kinds depend on the current targets.
  QObject::connect(menu, &QMenu::aboutToShow, menu, [this, menu] {
    menu->clear();
    add_field_creation_actions(*menu, [this](core::FieldKind kind) {
      const auto targets = host_.targets();
      return !targets.empty() && std::ranges::all_of(targets, [&](const LensFlareTarget& target) {
        return core::effect_owner_accepts_field(editor_.session.document(), target.selection.effect, kind,
                                                core::kLensFlareOcclusionTarget);
      });
    }, [this](core::FieldKind kind) { add_field(kind); });
  });
  add->setMenu(menu);
  layout->addWidget(add);
  root_->layout()->addWidget(row);
}

void LensFlareOcclusionControls::add_field(core::FieldKind kind) {
  std::vector<core::Uuid> owners;
  for (const auto& target : host_.targets()) owners.push_back(target.selection.effect);
  if (owners.empty()) return;
  const auto result = editor_.fields.create_field(kind, core::CreationMode::child,
      {std::string(core::kLensFlareOcclusionTarget)}, {}, std::move(owners));
  if (!result.ok) host_.failed(QString::fromStdString(result.message));
  else host_.changed();
}

void LensFlareOcclusionControls::show_fields() {
  const auto targets = host_.targets();
  if (targets.empty() || targets.front().field_layers.empty()) return;
  (void)reveal_field_layer(root_, targets.front().selection.effect, targets.front().field_layers.front());
}

void LensFlareOcclusionControls::rebuild_rows(const std::vector<LensFlareTarget>& entries) {
  if (rows_) rows_->deleteLater();
  bindings_ = AuthoredControlBindings{};
  pickers_.clear();
  rows_ = new QWidget(root_);
  rows_->setObjectName(QStringLiteral("LensFlareMaskOccluders"));
  rows_layout_ = new QVBoxLayout(rows_);
  rows_layout_->setContentsMargins(0, 0, 0, 0);
  rows_layout_->setSpacing(5);
  shown_ = entries.front().occluders;
  for (const auto& occluder : shown_) {
    const auto slot = occluder.id;
    const auto id = core::lens_flare_occluder_field(slot);
    auto* picker = make_object_reference_picker(editor_, rows_, QString::fromStdString(id), QStringLiteral("Mask Object"),
        [this, slot](std::optional<core::Uuid> value) {
          core::EffectProperties p;
          p.lens_flare_occluder = core::LensFlareOccluderPatch{slot, value};
          host_.apply(p);
        });
    picker->setObjectName(QString::fromStdString(id));
    picker->setReference(occluder.object);
    pickers_.emplace_back(slot, picker);
    bindings_.leading(editor_, picker, {.animatable = true, .addresses = [this, slot] { return slot_addresses(slot); },
        .property = id}, host_.changed, host_.failed, rows_);
    auto* remove = new QToolButton(rows_);
    remove->setObjectName(QStringLiteral("LensFlareRemoveOccluder"));
    set_icon_button(remove, u"trash-2", QStringLiteral("Remove Mask Object"), {16, 16});
    bind_attribute_help(remove, QStringLiteral("effect.item.lens_flare.remove_occluder"));
    QObject::connect(remove, &QToolButton::clicked, rows_, [this, slot] {
      // The slot's current object leaves every selected FX; an empty slot leaves its own FX.
      core::LensFlareOccludersEdit edit;
      for (const auto& target : host_.targets())
        for (const auto& occluder : target.occluders)
          if (occluder.id == slot && occluder.object) edit.remove.push_back(*occluder.object);
      edit.remove_slots.push_back(slot);
      core::EffectProperties p;
      p.lens_flare_occluders = std::move(edit);
      host_.apply(p);
    });
    auto* row = new QWidget(rows_);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(5);
    layout->addWidget(picker, 1);
    layout->addWidget(remove);
    rows_layout_->addWidget(row);
  }
  auto* add = make_object_reference_picker(editor_, rows_, QStringLiteral("lens_flare.add_occluder"),
      QStringLiteral("Add Mask Object"), [this](std::optional<core::Uuid> value) {
        if (!value) return;
        core::EffectProperties p;
        p.lens_flare_occluders = core::LensFlareOccludersEdit{{*value}, {}, {}};
        host_.apply(p);
      });
  add->setObjectName(QStringLiteral("LensFlareAddOccluder"));
  add->setReference(std::nullopt);
  bind_attribute_help(add, QStringLiteral("effect.item.lens_flare.add_occluder"));
  rows_layout_->addWidget(labelled(QStringLiteral("Add"), add, rows_));
  root_->layout()->addWidget(rows_);
}

void LensFlareOcclusionControls::refresh(const std::vector<LensFlareTarget>& entries) {
  if (entries.empty()) return;
  const auto& first = entries.front();
  const bool same_slots = rows_ && shown_.size() == first.occluders.size() &&
      std::ranges::equal(shown_, first.occluders, {}, &core::LensFlareOccluder::id, &core::LensFlareOccluder::id);
  if (!same_slots) rebuild_rows(entries);
  // Slot objects can change by animation or an edit without changing the slots.
  for (const auto& [slot, picker] : pickers_) {
    const auto found = std::ranges::find(first.occluders, slot, &core::LensFlareOccluder::id);
    if (picker && found != first.occluders.end()) picker->setReference(found->object);
  }
  shown_ = first.occluders;
  const auto layers = first.field_layers.size();
  const bool mixed = std::ranges::any_of(entries, [&](const LensFlareTarget& target) {
    return target.field_layers.size() != layers;
  });
  field_summary_->setText(mixed ? QString(QChar(0x2014)) : layers == 0 ? QStringLiteral("None") :
      layers == 1 ? QStringLiteral("1 layer") : QStringLiteral("%1 layers").arg(layers));
  // Show reveals an existing layer in the Fields tab; without one it has nothing to show.
  show_fields_->setVisible(layers > 0);
  bindings_.refresh();
}
} // namespace vecto::ui::windows
