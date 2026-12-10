// Levels' coupled input interval must remain valid in base intent. Keyed fields
// edit their track, not a baked copy of the sampled companion threshold.
bool prepare_animated_level_edit(Document& candidate, const DisplayedOwnerInputs& lazy_displayed,
    const EffectSelection& target, EffectProperties& p, bool auto_key,
    std::int32_t frame, AnimationInterpolation interpolation) {
  if (!p.levels && !p.levels_channel) return true;
  const Document& displayed=lazy_displayed.get();
  if (p.levels && p.levels_channel) return false;
  const auto find=[&](const Document& doc)->const EffectEntry* {
    const auto* effects=doc.effects.effect_entries(target.definition, target.effect);
    if (!effects) return nullptr;
    const auto found=std::ranges::find(*effects,target.effect,&EffectEntry::id);
    return found==effects->end() ? nullptr : &*found;
  };
  const auto* source=find(candidate); const auto* sampled=find(displayed);
  if (!source || !sampled || source->type!=EffectType::levels) return false;
  const auto base=source->levels;
  auto validation=*sampled;
  if (p.levels) validation.levels=*p.levels;
  if (p.levels_channel) {
    const auto i=static_cast<std::size_t>(p.levels_channel->channel);
    if (i>=base.channels.size()) return false;
#define LEVEL(MEMBER) if (p.levels_channel->MEMBER) validation.levels.channels[i].MEMBER=*p.levels_channel->MEMBER;
    LEVEL(input_black) LEVEL(input_white) LEVEL(gamma) LEVEL(output_black) LEVEL(output_white)
#undef LEVEL
  }
  if (!valid_effect_entry(validation)) return false;
  for (std::size_t i=0;i<base.channels.size();++i) {
    if (!p.levels && (!p.levels_channel || i!=static_cast<std::size_t>(p.levels_channel->channel))) continue;
    const auto key=[&](std::string_view member, double value, auto restore_base) {
      const AnimationPropertyAddress address{target.definition,
          effect_animation_property(target.effect,effect_levels_field(i,member))};
      const auto* track=candidate.find_container_animation_track(address.owner,address.property);
      if (track ? !track->enabled : !auto_key) return true;
      if (!animation_component_editable(candidate,address) ||
          !candidate.upsert_animation_key(address.owner,address.property,frame,value,interpolation)) return false;
      restore_base();
      return true;
    };
#define LEVEL(MEMBER) \
    if (p.levels || p.levels_channel->MEMBER) { \
      const auto value=p.levels ? p.levels->channels[i].MEMBER : *p.levels_channel->MEMBER; \
      if (!key(#MEMBER,value,[&] { if (p.levels) p.levels->channels[i].MEMBER=base.channels[i].MEMBER; \
                                  else p.levels_channel->MEMBER.reset(); })) return false; \
    }
    LEVEL(input_black) LEVEL(input_white) LEVEL(gamma) LEVEL(output_black) LEVEL(output_white)
#undef LEVEL
  }
  if (p.levels_channel && !p.levels_channel->input_black && !p.levels_channel->input_white &&
      !p.levels_channel->gamma && !p.levels_channel->output_black && !p.levels_channel->output_white)
    p.levels_channel.reset();
  return true;
}
