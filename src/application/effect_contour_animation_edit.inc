bool prepare_contour_remap_edit(const DisplayedOwnerInputs& lazy_displayed,const std::vector<EffectSelection>& targets,
    const EffectSelection& target,EffectProperties& properties) {
  if(!properties.contour_remap) return true;
  const Document& displayed=lazy_displayed.get();
  auto& edit=*properties.contour_remap;
  const auto primary=locate_effect(displayed,edit.source_effect);
  if(!primary || std::ranges::find(targets,*primary)==targets.end()) return false;
  const auto find=[&](const EffectSelection& selection) {
    const auto address=effect_animation_property(selection.effect,"contour.");auto field=std::string_view(address);
    return effect_animation_target(displayed,selection.definition,field);
  };
  const auto* source=find(*primary);const auto* shown=find(target);
  if(!source || !shown || source->type!=EffectType::contour_lines || shown->type!=EffectType::contour_lines) return false;
  auto points=corresponding_profile_edit(source->contour.remap,shown->contour.remap,
      edit.points,target==*primary,edit.replace_values,true);
  if(!points) return false;
  edit.source_effect=target.effect;edit.points=std::move(*points);return true;
}
bool prepare_contour_animation(Document& candidate,const Document& source,const DisplayedOwnerInputs& lazy_displayed,
    const std::vector<EffectSelection>& targets,const EffectProperties& properties,bool auto_key,
    std::int32_t frame,AnimationInterpolation interpolation) {
  if(!properties.contour_remap) return true;
  const Document& displayed=lazy_displayed.get();
  const auto find=[&](auto& document,const EffectSelection& target) {
    const auto address=effect_animation_property(target.effect,"contour.");auto field=std::string_view(address);
    return effect_animation_target_in(document,target.definition,field);
  };
  std::vector<EffectSelection> visited;std::vector<AnimationSample> keys;
  for(const auto& target:targets) {
    if(std::ranges::find(visited,target)!=visited.end()) continue;
    visited.push_back(target);
    const auto* base=find(source,target);const auto* shown=find(displayed,target);
    auto* next=find(candidate,target);
    if(!base || !shown || !next || base->type!=EffectType::contour_lines) return false;
    if(!stage_profile_point_animation(candidate,source,target.definition,next->contour.remap,
        base->contour.remap,shown->contour.remap,[&](const Uuid& point,std::string_view field) {
          return effect_animation_property(target.effect,contour_remap_field(point,field));
        },auto_key,keys,true) || !valid_effect_entry(*next)) return false;
  }
  for(const auto& key:keys)
    if(!candidate.upsert_animation_key(key.owner,key.property,frame,key.value,interpolation)) return false;
  return true;
}
