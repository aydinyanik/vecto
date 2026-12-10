void AdvancedEffectControls::refresh_light_rays() {
  const bool active=effect_ && effect_->type==core::EffectType::light_rays;
  rays_projection_row_->setVisible(active);rays_occluder_row_->setVisible(active);
  rays_ramp_direction_row_->setVisible(active && effect_->light_color_mode==core::LightColorMode::ramp);
  if(!active) return;
  const auto entries=selected_intents();
  const auto mode=[&](QComboBox* control,bool core::EffectEntry::*member,bool invert) {
    const bool mixed=std::ranges::any_of(entries,[&](const auto* e) {return e->*member!=(*effect_).*member;});
    control->setPlaceholderText(QString(QChar(0x2014)));control->setCurrentIndex(mixed?-1:int(((*effect_).*member)!=invert));control->setProperty("vectoMixed",mixed);
  };
  mode(rays_projection_,&core::EffectEntry::projected_perspective,true);mode(rays_ramp_direction_,&core::EffectEntry::rays_ramp_along,false);
  const QSignalBlocker blocker(rays_occluders_);rays_occluders_->clear();rays_occluders_->addItem("Occluders…");
  const auto& doc=editor_.session.displayed_document();
  for(const auto& target:selected_(core::EffectType::light_rays)) if(const auto* effects=doc.effects.effect_entries(target.definition, target.effect))
    for(const auto& mask:*effects) if(mask.type==core::EffectType::mask && core::mask_targets(mask.mask.target,core::MaskTarget::effect) && (!mask.mask_target || mask.mask_target==target.effect) && mask.mask.placement==core::MaskPlacement::occluder) {
      const auto* source=mask.mask_source?doc.object_of(*mask.mask_source):nullptr;
      rays_occluders_->addItem(source?QString::fromStdString(source->name):QStringLiteral("Unassigned occluder"),QStringList{QString::fromStdString(target.definition.text()),QString::fromStdString(mask.id.text())});
    }
}
