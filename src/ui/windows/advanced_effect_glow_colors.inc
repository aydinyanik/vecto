void AdvancedEffectControls::setup_glow_colors(QVBoxLayout* layout) {
  const auto color=[&](const char* label,const char* property,core::Color core::EffectEntry::*member,
      std::optional<core::Color> core::EffectProperties::*edit) {
    const auto preview=[this,edit](core::Color value) {core::EffectProperties p;p.*edit=value;stream(p);};
    auto* control=new CompactAppearanceColorControl(QString::fromUtf8(label),false,
        {[this] {return begin_gesture();},preview,[this] {commit_gesture();},[this] {cancel_gesture();},{},{}},
        light_effect_,core::Color{255,255,255,255},true);
    control->setObjectName(QString::fromUtf8(property));
    control->configureAnimation(editor_,[this,property] {
      std::vector<core::AnimationPropertyAddress> result;
      if (effect_ && effect_->type==core::EffectType::exponential_glow)
        for (const auto& target:selected_(effect_->type))
          result.push_back({target.definition,core::effect_animation_property(target.effect,property)});
      return result;
    },[this] {refresh_after_edit();},failed_);
    control->setSamplePreview([this,member,edit](core::Color value) {
      if (!begin_gesture()) return;
      for (const auto& target:gesture_effects_) {
        const auto* entries=editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
        if (!entries) continue;
        const auto found=std::ranges::find(*entries,target.effect,&core::EffectEntry::id);
        if (found==entries->end()) continue;
        value.alpha=((*found).*member).alpha;core::EffectProperties p;p.*edit=value;
        if (!effect_edit_.check(editor_.effects.set_effect_properties({target},p))) return;
      }
      update_local({});previewed_();
    });
    layout->addWidget(control);return control;
  };
  glow_core_color_=color("Core Color","glow_core_color",&core::EffectEntry::glow_core_color,&core::EffectProperties::glow_core_color);
  glow_outer_color_=color("Outer Color","shadow_color",&core::EffectEntry::shadow_color,&core::EffectProperties::shadow_color);
}

void AdvancedEffectControls::refresh_glow_colors() {
  const bool active=effect_ && effect_->type==core::EffectType::exponential_glow;
  glow_core_color_->setVisible(active);glow_outer_color_->setVisible(active);
  if (!active) return;
  const auto entries=selected_intents();
  const auto refresh=[&](auto* control,core::Color core::EffectEntry::*member) {
    const auto value=(*effect_).*member;control->setColor(value);
    control->setMixedColor(std::ranges::any_of(entries,[&](const auto* e) {return e->*member!=value;}));
    control->setEnabled(effect_->light_color_mode!=core::LightColorMode::source);
  };
  refresh(glow_core_color_,&core::EffectEntry::glow_core_color);
  refresh(glow_outer_color_,&core::EffectEntry::shadow_color);
}
