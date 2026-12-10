// Map displayed Echo edits before the document setter validates retained tracks;
// a temporary whole-profile replacement could otherwise remove another owner's
// animated interiors. Endpoints share roles and interiors share authored ordinals.
#include "profile_point_animation_edit.inc"
#include "effect_profile_animation_edit.inc"
bool prepare_echo_profile_edit(const DisplayedOwnerInputs& lazy_displayed,const std::vector<EffectSelection>& targets,
    const EffectSelection& target,EffectProperties& properties) {
  if(!properties.echo_profile) return true;
  const Document& displayed=lazy_displayed.get();
  return prepare_effect_profile_edit(displayed,targets,target,*properties.echo_profile,"echo.",
      EffectType::echo,&EffectEntry::echo_profiles);
}

bool prepare_echo_animation(Document& candidate,const Document& source,const DisplayedOwnerInputs& lazy_displayed,
    const std::vector<EffectSelection>& targets,const EffectProperties& properties,bool auto_key,
    std::int32_t frame,AnimationInterpolation interpolation) {
  if(!properties.echo_profile) return true;
  const Document& displayed=lazy_displayed.get();
  return prepare_effect_profile_animation(candidate,source,displayed,targets,properties.echo_profile->channel,
      "echo.",EffectType::echo,&EffectEntry::echo_profiles,&effect_echo_point_field,
      auto_key,frame,interpolation);
}
