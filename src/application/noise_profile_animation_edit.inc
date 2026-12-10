bool prepare_noise_profile_animation(Document& candidate,const Uuid& owner,const std::string& prefix,
    const ScalarNoiseSettings& base,const ScalarNoiseSettings& displayed,
    const std::vector<SplineProfilePoint>& requested,bool auto_key,std::int32_t frame,
    AnimationInterpolation interpolation,ScalarNoiseSettings& result) {
  if(!animation_component_editable(candidate,{owner,prefix+"frequency"})) return false;
  for(const auto& point:requested)
    if(!is_uuid_v7(point.id.text()) || std::ranges::count(requested,point.id,&SplineProfilePoint::id)!=1) return false;
  for(const auto& point:base.remap) if(std::ranges::find(requested,point.id,&SplineProfilePoint::id)==requested.end()) {
    const auto address=prefix+noise_profile_field(point.id,{});
    if(std::ranges::any_of(candidate.base_animation_tracks(),[&](const auto& track) {
      return track.owner==owner && track.property.starts_with(address);
    })) return false;
  }
  result.remap=requested;
  std::vector<AnimationSample> keys;
  for(std::size_t i=0;i<result.remap.size();++i) {
    auto& point=result.remap[i];
    const auto old=std::ranges::find(base.remap,point.id,&SplineProfilePoint::id);
    const auto shown=std::ranges::find(displayed.remap,point.id,&SplineProfilePoint::id);
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) \
    { \
      const bool changed=shown==displayed.remap.end() || point.MEMBER!=shown->MEMBER; \
      if(!changed && old!=base.remap.end()) point.MEMBER=old->MEMBER; \
      else if(changed && profile_animation_field_used(ID,i,result.remap.size())) { \
        const auto property=prefix+noise_profile_field(point.id,ID); \
        const auto* track=candidate.find_base_animation_track(owner,property); \
        if(track ? track->enabled : auto_key) { \
          keys.push_back({{},owner,property,point.MEMBER}); \
          if(old!=base.remap.end()) point.MEMBER=old->MEMBER; \
        } \
      } \
    }
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
  }
  // Resolve newly authored point IDs before key validation, without publishing.
  auto* target=mutable_canonical_noise_target(candidate,owner,prefix);
  if(!target || !valid_scalar_noise_settings(result)) return false;
  target->remap=result.remap;
  for(const auto& key:keys) {
    if(!animation_component_editable(candidate,{owner,key.property}) ||
        !candidate.upsert_animation_key(owner,key.property,frame,key.value,interpolation)) return false;
  }
  return true;
}
