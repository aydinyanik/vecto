// Echo and Bevel profile edits share owner-local correspondence and sampled-coordinate
// staging; each effect supplies its property prefix, type, profiles and point fields.
using EffectProfileChannels=decltype(EffectEntry::echo_profiles);
using EffectProfilePointField=std::string(*)(std::size_t,const Uuid&,std::string_view);
template<class ProfileEdit>
bool prepare_effect_profile_edit(const Document& displayed,const std::vector<EffectSelection>& targets,
    const EffectSelection& target,ProfileEdit& edit,std::string_view prefix,EffectType type,
    EffectProfileChannels EffectEntry::*profiles) {
  const auto primary=locate_effect(displayed,edit.source_effect);
  if(!primary || std::ranges::find(targets,*primary)==targets.end() ||
      edit.channel>=std::tuple_size_v<EffectProfileChannels>) return false;
  const auto find=[&](const EffectSelection& selection) {
    const auto address=effect_animation_property(selection.effect,prefix);
    auto field=std::string_view(address);
    return effect_animation_target(displayed,selection.definition,field);
  };
  const auto* source=find(*primary);
  const auto* shown=find(target);
  if(!source || !shown || source->type!=type || shown->type!=type) return false;
  auto points=corresponding_profile_edit((source->*profiles)[edit.channel],(shown->*profiles)[edit.channel],
      edit.points,target==*primary,edit.replace_values,true);
  if(!points) return false;
  edit.source_effect=target.effect;
  edit.points=std::move(*points);
  return true;
}

bool prepare_effect_profile_animation(Document& candidate,const Document& source,const Document& displayed,
    const std::vector<EffectSelection>& targets,std::size_t channel,std::string_view prefix,EffectType type,
    EffectProfileChannels EffectEntry::*profiles,EffectProfilePointField point_field,bool auto_key,
    std::int32_t frame,AnimationInterpolation interpolation) {
  if(channel>=std::tuple_size_v<EffectProfileChannels>) return false;
  const auto find=[&](auto& document,const EffectSelection& target) {
    const auto address=effect_animation_property(target.effect,prefix);
    auto field=std::string_view(address);
    return effect_animation_target_in(document,target.definition,field);
  };
  std::vector<EffectSelection> visited;
  std::vector<AnimationSample> keys;
  for(const auto& target:targets) {
    if(std::ranges::find(visited,target)!=visited.end()) continue;
    visited.push_back(target);
    const auto* base=find(source,target);
    const auto* shown=find(displayed,target);
    auto* next=find(candidate,target);
    if(!base || !shown || !next || base->type!=type) return false;
    if(!stage_profile_point_animation(candidate,source,target.definition,(next->*profiles)[channel],
        (base->*profiles)[channel],(shown->*profiles)[channel],
        [&](const Uuid& point,std::string_view field) {
          return effect_animation_property(target.effect,point_field(channel,point,field));
        },auto_key,keys,true) || !valid_effect_entry(*next)) return false;
  }
  for(const auto& key:keys)
    if(!candidate.upsert_animation_key(key.owner,key.property,frame,key.value,interpolation)) return false;
  return true;
}
