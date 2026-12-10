#include "advanced_effect_controls.hpp"
#include "vecto/core/published_frame.hpp"

namespace vecto::ui::windows {
std::vector<core::EffectSelection> AdvancedEffectControls::shadow_space_targets() const {
  auto targets = selected_(core::EffectType::unknown);
  std::erase_if(targets, [&](const auto& selection) {
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);
    if (!entries) return true;
    const auto found = std::ranges::find(*entries, selection.effect, &core::EffectEntry::id);
    return found == entries->end() ||
        (found->type != core::EffectType::drop_shadow && found->type != core::EffectType::inner_shadow);
  });
  return targets;
}

void AdvancedEffectControls::setup_shadow_space(QVBoxLayout* root) {
  shadow_space_ = new QComboBox(this);
  shadow_space_->setObjectName(QStringLiteral("EffectShadowSpace"));
  shadow_space_->setAccessibleName(QStringLiteral("Shadow transform space"));
  shadow_space_->addItems({QStringLiteral("Object"), QStringLiteral("Canvas")});
  shadow_space_->setToolTip(QStringLiteral(
      "Object: the offset follows the object's transforms. "
      "Canvas: the offset uses canvas axes and units, keeping its direction when the object or its parent rotates."));
  initialize_property(shadow_space_, 0);
  shadow_space_row_ = keyed(shadow_space_, "shadow_space", QStringLiteral("Space"));
  root->addWidget(shadow_space_row_);
  bind_default(shadow_space_, &core::EffectProperties::shadow_space, core::EffectEntry{}.shadow_space);
  connect(shadow_space_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    core::EffectProperties properties;
    properties.shadow_space = static_cast<core::ShadowSpace>(index);
    apply_once(properties, "Set Shadow Space");
  });
}

void AdvancedEffectControls::refresh_shadow_space() {
  shadow_space_row_->setVisible(effect_ &&
      (effect_->type == core::EffectType::drop_shadow || effect_->type == core::EffectType::inner_shadow));
  if (!effect_) return;
  std::optional<core::ShadowSpace> first;
  bool mixed = false;
  for (const auto& selection : shadow_space_targets()) {
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);
    const auto& entry = *std::ranges::find(*entries, selection.effect, &core::EffectEntry::id);
    if (!first) first = entry.shadow_space;
    mixed |= entry.shadow_space != *first;
  }
  set_combo_mixed(*shadow_space_, mixed, int(first.value_or(effect_->shadow_space)),
                  QStringLiteral("Multiple shadow spaces"));
}
} // namespace vecto::ui::windows
