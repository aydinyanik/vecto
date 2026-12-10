// Uses the same owner-local correspondence and sampled-coordinate staging as Echo.
bool prepare_bevel_profile_edit(const DisplayedOwnerInputs& lazy_displayed,const std::vector<EffectSelection>& targets,
    const EffectSelection& target,EffectProperties& properties) {
  if (!properties.bevel_profile) return true;
  const Document& displayed=lazy_displayed.get();
  return prepare_effect_profile_edit(displayed,targets,target,*properties.bevel_profile,"bevel.",
      EffectType::bevel_emboss,&EffectEntry::bevel_profiles);
}
bool prepare_bevel_animation(Document& candidate,const Document& source,const DisplayedOwnerInputs& lazy_displayed,
    const std::vector<EffectSelection>& targets,const EffectProperties& properties,bool auto_key,
    std::int32_t frame,AnimationInterpolation interpolation) {
  if (!properties.bevel_profile) return true;
  const Document& displayed=lazy_displayed.get();
  return prepare_effect_profile_animation(candidate,source,displayed,targets,properties.bevel_profile->channel,
      "bevel.",EffectType::bevel_emboss,&EffectEntry::bevel_profiles,&effect_bevel_point_field,
      auto_key,frame,interpolation);
}
