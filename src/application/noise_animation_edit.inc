#include "noise_profile_animation_edit.inc"
// Shared Fill/FX edit preparation. A per-field patch starts from displayed
// settings; only addressed static fields may reach base intent.
bool prepare_noise_animation_edit(Document& candidate,const Uuid& owner,const std::string& prefix,
    const ScalarNoiseSettings& base,const ScalarNoiseSettings& displayed,
    const std::optional<ScalarNoiseSettings>& whole,const std::optional<ScalarNoiseProperties>& patch,
    bool auto_key,std::int32_t frame,AnimationInterpolation interpolation,ScalarNoiseSettings& result) {
  if(whole && patch) return false;
  auto requested=whole.value_or(displayed);
  if(patch) patch->apply(requested);
  if(!valid_scalar_noise_settings(requested)) return false;
  result=base;
  const auto key=[&](std::string_view field,const AnimationValue& value,bool& active) {
    const auto property=prefix+std::string(field);
    const auto* track=candidate.find_container_animation_track(owner,property);
    active=track ? track->enabled : auto_key;
    if(!animation_component_editable(candidate,{owner,property})) return false;
    if(!active) return true;
    return candidate.upsert_animation_key(owner,property,frame,value,interpolation).has_value();
  };
#define NOISE_FIELD(MEMBER,LOW,HIGH) \
  if(whole || (patch && patch->MEMBER)) { \
    bool active{}; if(!key(#MEMBER,noise_animation_value(requested.MEMBER),active)) return false; \
    if(!active) result.MEMBER=requested.MEMBER; \
  }
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
  if((whole || (patch && patch->remap)) &&
      !prepare_noise_profile_animation(candidate,owner,prefix,base,displayed,requested.remap,
          auto_key,frame,interpolation,result)) return false;
  // A static metric incompatible with a keyed-away base Output needs its own
  // key (or Auto Key), rather than silently altering the other authored field.
  return valid_scalar_noise_settings(result);
}
