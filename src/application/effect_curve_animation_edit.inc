// Preserve per-owner base curves while keying only the fields changed by the
// shared spline editor. Topology edits are authored operations, not baked frames.
bool prepare_curve_animation(Document& candidate,const Document& source,const DisplayedOwnerInputs& lazy_displayed,
    const std::vector<EffectSelection>& targets,const EffectProperties& p,bool auto_key,
    std::int32_t frame,AnimationInterpolation interpolation) {
  if(!p.curves && !p.curve_channel && !p.reset_all_curves) return true;
  const Document& displayed=lazy_displayed.get();
  const EffectEntry* source_display{};
  if(p.curve_channel && !p.curve_channel->reset_to_identity) {
    const auto located=locate_effect(displayed,p.curve_channel->source_effect);
    if(!located) return false;
    auto address=effect_animation_property(located->effect,{});
    auto field=std::string_view(address);
    source_display=effect_animation_target(displayed,located->definition,field);
    if(!source_display || source_display->type!=EffectType::curves) return false;
  }
  std::vector<AnimationSample> keys;
  std::vector<EffectSelection> seen;
  for(const auto& target:targets) {
    if(std::ranges::find(seen,target)!=seen.end()) continue;
    seen.push_back(target);
    auto address=effect_animation_property(target.effect,{});
    auto field=std::string_view(address),base_field=field;
    const auto* base=effect_animation_target(source,target.definition,base_field);
    auto* current = mutable_effect_animation_target(candidate,target.definition,field);
    if(!base || !current || current->type!=EffectType::curves) return false;
    auto& effect=*current;
    for(std::size_t channel=0;channel<effect.curves.channels.size();++channel) {
      if(p.curve_channel && channel!=static_cast<std::size_t>(p.curve_channel->channel)) continue;
      auto& points=effect.curves.channels[channel];
      const auto& old=base->curves.channels[channel];
      // Reset/resampling/deletion must not silently discard animated point IDs.
      for(const auto& point:old) if(std::ranges::find(points,point.id,&SplineProfilePoint::id)==points.end()) {
        const auto prefix=effect_animation_property(target.effect,effect_curve_point_field(channel,point.id,{}));
        if(std::ranges::any_of(source.base_animation_tracks(),[&](const auto& track) {
          return track.owner==target.definition && track.property.starts_with(prefix);
        })) return false;
      }
      for(std::size_t index=0;index<points.size();++index) {
        auto& point=points[index];
        const auto prior=std::ranges::find(old,point.id,&SplineProfilePoint::id);
        const SplineProfilePoint* comparison{};
        const SplineProfilePoint* requested{};
        if(source_display && index<p.curve_channel->points.size()) {
          requested=&p.curve_channel->points[index];
          const auto& shown=source_display->curves.channels[channel];
          const auto found=std::ranges::find(shown,requested->id,&SplineProfilePoint::id);
          if(found!=shown.end()) comparison=&*found;
        }
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) \
        { \
          const bool explicit_coordinate=requested && p.curve_channel && p.curve_channel->coordinate && \
              requested->id==p.curve_channel->coordinate->point && \
              std::string_view(ID)==(p.curve_channel->coordinate->input ? "position" : "value"); \
          const bool changed=explicit_coordinate || !comparison || requested->MEMBER!=comparison->MEMBER; \
          if(!changed && prior!=old.end()) point.MEMBER=prior->MEMBER; \
          else if(changed) { \
            const auto property=effect_animation_property(target.effect,effect_curve_point_field(channel,point.id,ID)); \
            if(!animation_component_editable(candidate,{target.definition,property})) return false; \
            const auto* track=candidate.find_base_animation_track(target.definition,property); \
            if(track ? track->enabled : auto_key) { \
              keys.push_back({{},target.definition,property,point.MEMBER}); \
              if(prior!=old.end()) point.MEMBER=prior->MEMBER; \
            } \
          } \
        }
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
      }
    }
    if(!valid_effect_entry(effect)) return false;
  }
  for(const auto& key:keys) if(!candidate.upsert_animation_key(key.owner,key.property,frame,key.value,interpolation)) return false;
  return true;
}
