// Shared stable-ID profile staging for ordinary node, deformer and effect commands.
// Callers validate topology/locks and publish only after all fields are staged.
template<class Point,class Property>
bool stage_profile_point_animation(Document& candidate,const Document& source,const Uuid& owner,
    std::vector<Point>& points,const std::vector<Point>& base,const std::vector<Point>& shown,
    Property property_for,bool auto_key,std::vector<AnimationSample>& keys,bool used_fields_only=false,
    std::optional<std::pair<Uuid,std::string_view>> explicit_coordinate={}) {
  for(const auto& point:base) if(std::ranges::find(points,point.id,&Point::id)==points.end()) {
    const auto prefix=property_for(point.id,std::string_view{});
    if(std::ranges::any_of(source.container_animation_tracks(),[&](const auto& track) {
      return track.owner==owner && track.property.starts_with(prefix);
    })) return false;
  }
  for(std::size_t index=0;index<points.size();++index) {
    auto& point=points[index];
    const auto old=std::ranges::find(base,point.id,&Point::id);
    const auto visible=std::ranges::find(shown,point.id,&Point::id);
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) \
    { \
      const bool changed=visible==shown.end() || point.MEMBER!=visible->MEMBER || \
          (explicit_coordinate && explicit_coordinate->first==point.id && explicit_coordinate->second==ID); \
      if(!changed && old!=base.end()) point.MEMBER=old->MEMBER; \
      else if(changed && (!used_fields_only || profile_animation_field_used(ID,index,points.size()))) { \
        const auto property=property_for(point.id,ID); \
        if(property.empty()) { /* Derived circular seam coordinate. */ } \
        else { \
        if(!animation_component_editable(candidate,{owner,property})) return false; \
        const auto* track=candidate.find_container_animation_track(owner,property); \
        if(track ? track->enabled : auto_key) { \
          keys.push_back({{},owner,property,point.MEMBER}); \
          if(old!=base.end()) point.MEMBER=old->MEMBER; \
        } \
        } \
      } \
    }
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
  }
  return true;
}
