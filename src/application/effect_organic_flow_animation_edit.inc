bool prepare_organic_remap_edit(const DisplayedOwnerInputs& lazy_displayed,const std::vector<EffectSelection>& targets,
    const EffectSelection& target,EffectProperties& properties) {
  if (!properties.organic_source_remap) return true;
  const Document& displayed=lazy_displayed.get();
  auto& edit=*properties.organic_source_remap;
  const auto primary=locate_effect(displayed,edit.source_effect);
  if (!primary || std::ranges::find(targets,*primary)==targets.end()) return false;
  const auto find=[&](const EffectSelection& selection) {
    const auto address=effect_animation_property(selection.effect,"organic_flow."); auto field=std::string_view(address);
    return effect_animation_target(displayed,selection.definition,field);
  };
  const auto* source=find(*primary); const auto* shown=find(target);
  if (!source || !shown || source->type!=EffectType::organic_flow || shown->type!=EffectType::organic_flow) return false;
  auto points=corresponding_profile_edit(source->organic_flow.source_remap,shown->organic_flow.source_remap,
      edit.points,target==*primary,edit.replace_values,true);
  if (!points) return false;
  edit.source_effect=target.effect; edit.points=std::move(*points); return true;
}
bool prepare_organic_remap_animation(Document& candidate,const Document& source,const DisplayedOwnerInputs& lazy_displayed,
    const std::vector<EffectSelection>& targets,const EffectProperties& properties,bool auto_key,
    std::int32_t frame,AnimationInterpolation interpolation) {
  if (!properties.organic_source_remap) return true;
  const Document& displayed=lazy_displayed.get();
  const auto find=[&](auto& document,const EffectSelection& target) {
    const auto address=effect_animation_property(target.effect,"organic_flow."); auto field=std::string_view(address);
    return effect_animation_target_in(document,target.definition,field);
  };
  std::vector<EffectSelection> visited; std::vector<AnimationSample> keys;
  for (const auto& target:targets) {
    if (std::ranges::find(visited,target)!=visited.end()) continue;
    visited.push_back(target);
    const auto* base=find(source,target); const auto* shown=find(displayed,target);
    auto* next=find(candidate,target);
    if (!base || !shown || !next || base->type!=EffectType::organic_flow) return false;
    if (!stage_profile_point_animation(candidate,source,target.definition,next->organic_flow.source_remap,
        base->organic_flow.source_remap,shown->organic_flow.source_remap,[&](const Uuid& point,std::string_view field) {
          return effect_animation_property(target.effect,organic_source_remap_field(point,field));
        },auto_key,keys,true) || !valid_effect_entry(*next)) return false;
  }
  for (const auto& key:keys)
    if (!candidate.upsert_animation_key(key.owner,key.property,frame,key.value,interpolation)) return false;
  return true;
}
