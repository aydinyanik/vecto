#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "particles_3d_authored_properties.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/particles_3d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <type_traits>

namespace vecto::core {
bool is_particle_3d_target(const Document& document,const Uuid& owner) noexcept {
  const auto* group=document.find_group(owner);
  return group && group->particles_3d && (group->particles_3d->role==Particle3DRole::system ||
      group->particles_3d->role==Particle3DRole::group);
}
bool is_particle_3d_system(const Document& document,const Uuid& owner) noexcept {
  const auto* group=document.find_group(owner);
  return group && group->particles_3d && group->particles_3d->role==Particle3DRole::system;
}
std::vector<Uuid> particle_3d_condition_chain(const Document& document,const Uuid& node) {
  std::vector<Uuid> result;
  for(auto owner=document.parent_of(node);owner;owner=document.parent_of(*owner)) {
    const auto* group=document.find_group(*owner);
    if(!group || !group->particles_3d || group->particles_3d->role==Particle3DRole::system)break;
    if(group->particles_3d->role==Particle3DRole::condition)result.push_back(*owner);
  }
  std::ranges::reverse(result);
  return result;
}
namespace {
std::string condition_number(double value) {
  char text[32];std::snprintf(text,sizeof text,"%.2f",value);
  std::string result=text;
  while(result.back()=='0')result.pop_back();
  if(result.back()=='.')result.pop_back();
  return result=="-0"?"0":result;
}
}
std::string particle_3d_condition_test_text(const Particle3DIntent& value) {
  using P=Particle3DConditionProperty;
  std::string result;
  if(value.condition_property==P::always)result=value.condition_chance<1?"Chance":"Every particle";
  else if(value.condition_property==P::collided)result="Collided";
  else if(value.condition_property==P::died)result="Died";
  else if(value.condition_property==P::avoided)result="Avoided";
  else {
    constexpr std::array names{"", "Age", "Life", "Speed", "Position", "Velocity", "Collisions", "", "", "Field"};
    constexpr std::array axes{" X", " Y", " Z", " Length"};
    result=names[std::size_t(value.condition_property)];
    if(value.condition_property==P::position || value.condition_property==P::velocity)result+=axes[std::size_t(value.condition_extract)];
    const bool life=value.condition_property==P::life || value.condition_property==P::field;
    const char* unit=value.condition_property==P::age?" s":life?"%":value.condition_property==P::position?" px":
        value.condition_property==P::collisions?"":" px/s";
    const auto number=[&](double v){return condition_number(life?v*100:v)+unit;};
    const auto low=std::min(value.condition_value,value.condition_value_2),high=std::max(value.condition_value,value.condition_value_2);
    const auto range=[&]{return condition_number(life?low*100:low)+"–"+number(high);};
    switch(value.condition_comparison) {
      case Particle3DComparison::greater: result+=" > "+number(value.condition_value);break;
      case Particle3DComparison::less: result+=" < "+number(value.condition_value);break;
      case Particle3DComparison::equal: result+=" = "+number(value.condition_value);break;
      case Particle3DComparison::not_equal: result+=" ≠ "+number(value.condition_value);break;
      case Particle3DComparison::between: result+=" between "+range();break;
      case Particle3DComparison::outside: result+=" outside "+range();break;
    }
  }
  if(value.condition_chance<1)result+=(value.condition_property==P::always?" ":" · ")+condition_number(value.condition_chance*100)+"%";
  return result;
}
std::string particle_3d_condition_text(const Document& document,const Uuid& condition) {
  const auto* group=document.find_group(condition);
  if(!group || !group->particles_3d || group->particles_3d->role!=Particle3DRole::condition)return {};
  const auto& value=*group->particles_3d;
  if(value.condition_bypass)return "bypassed";
  const bool nested=!particle_3d_condition_chain(document,condition).empty();
  constexpr std::array words{"", "or ", "xor ", "not "};
  const auto combine=nested || value.condition_combine==Particle3DCombine::not_?words[std::size_t(value.condition_combine)]:"";
  return combine+particle_3d_condition_test_text(value);
}
std::string particle_3d_applies_when(const Document& document,const Uuid& node) {
  auto chain=particle_3d_condition_chain(document,node);
  if(const auto* group=document.find_group(node);group && group->particles_3d && group->particles_3d->role==Particle3DRole::condition)
    chain.push_back(node);
  std::string result;
  constexpr std::array words{" and ", " or ", " xor ", " and not "};
  for(const auto& id:chain) {
    const auto& value=*document.find_group(id)->particles_3d;
    if(value.condition_bypass)continue;
    if(result.empty())result=(value.condition_combine==Particle3DCombine::not_?"not ":"")+particle_3d_condition_test_text(value);
    else result+=words[std::size_t(value.condition_combine)]+particle_3d_condition_test_text(value);
  }
  return result;
}
bool valid_particles_3d(const Particle3DIntent& value) noexcept {
  if(!particle_3d_role_info(value.role) || value.space>Particle3DSpace::local || value.look_shape>Particle3DShape::object ||
      value.look_blend>Particle3DBlend::add || value.emitter_shape>Particle3DEmitterShape::object || value.image_weight>Particle3DImageWeight::darkness ||
      value.object_emit>Particle3DObjectEmit::splats || value.object_fill>Particle3DObjectFill::grid ||
      value.emit_from>Particle3DEmitFrom::stroke || value.distribution>Particle3DDistribution::even || value.direction>Particle3DDirection::random || value.emission>Particle3DEmission::burst ||
      value.shutter>Particle3DShutter::custom || value.cache_retime>Particle3DCacheRetime::frame ||
      value.cache_outside>Particle3DCacheOutside::hide || value.collide_shape>Particle3DColliderShape::capsule ||
      value.collide_side>Particle3DCollideSide::inside || value.collision>Particle3DCollision::kill ||
      value.speed_mode>Particle3DSpeedMode::scale || value.kill_mode>Particle3DKillMode::field ||
      value.kill_shape>Particle3DColliderShape::capsule || value.kill_side>Particle3DCollideSide::inside ||
      value.spin_axis>Particle3DSpinAxis::z || value.align_axis>Particle3DAlignAxis::z ||
      value.follow_end>Particle3DFollowEnd::kill || value.form_operation>Particle3DFormOperation::vertices_ordered_random ||
      value.form_distribution>Particle3DFormDistribution::random || value.form_approach>Particle3DFormApproach::speed ||
      value.form_arrival>Particle3DFormArrival::kill || value.sprite_timing>Particle3DSpriteTiming::frame_by_age ||
      value.sprite_pick>Particle3DSpritePick::random ||
      value.trail_blend>Particle3DBlend::add || value.trail_color>Particle3DTrailColor::gradient ||
      value.connect_blend>Particle3DBlend::add || value.connect_color_mode>Particle3DConnectColor::custom ||
      std::ranges::any_of(value.kaleidoscope_mirror,[](auto mirror){return mirror>Particle3DKaleidoscopeMirror::negative;}) ||
      value.kaleidoscope_radial>Particle3DKaleidoscopeRadial::wedge || value.kaleidoscope_axis>Particle3DKaleidoscopeAxis::z ||
      value.neighbour_mode>Particle3DNeighbourMode::fast || value.neighbours>Particle3DNeighbours::all ||
      value.avoid_response>Particle3DAvoidResponse::kill || value.avoid_blocked>Particle3DAvoidBlocked::keep_going || value.condition_property>Particle3DConditionProperty::avoided ||
      value.condition_extract>Particle3DExtract::length || value.condition_comparison>Particle3DComparison::outside ||
      value.condition_combine>Particle3DCombine::not_ || !finite_animation_value(AnimationValue{value.look_color}) ||
      !finite_animation_value(AnimationValue{value.fog_color}) ||
      !finite_animation_value(AnimationValue{value.connect_color}))return false;
  for(const auto& spec:kParticle3DNumbers) {
    const auto number=value.*spec.member;
    if(!std::isfinite(number)||number<spec.minimum||number>spec.maximum||
        (spec.integral&&std::floor(number)!=number))return false;
  }
  // Only a Change Group (its target) and an Emitter (its Shape Particles Source) name a group.
  if(value.role!=Particle3DRole::change_group && value.role!=Particle3DRole::emitter && !value.target.empty())return false;
  if(!value.target.empty() && !is_uuid_v7(value.target.text()))return false;
  // Only an Avoid, a Follow Surface and a Form list objects, each in its own list: each once, up to the limit.
  for(const auto* list:{particle_3d_object_list(Particle3DRole::avoid),particle_3d_object_list(Particle3DRole::surface_follow),
      particle_3d_object_list(Particle3DRole::form)}) {
    const auto& objects=value.*list->member;
    if(value.role!=list->role && !objects.empty())return false;
    if(objects.size()>kParticle3DAvoidObjectLimit)return false;
    for(std::size_t index=0;index<objects.size();++index) {
      const auto& object=objects[index];
      if(!is_uuid_v7(object.text()))return false;
      if(std::find(objects.begin(),objects.begin()+std::ptrdiff_t(index),object)!=objects.begin()+std::ptrdiff_t(index))return false;
    }
  }
  // Two profiles and a gradient: an appearance owner's over-life shaping, a Trail's along it.
  const auto shaping=[](const std::vector<SplineProfilePoint>& first,const std::vector<SplineProfilePoint>& second,
      const std::vector<GradientStop>& stops) {
    if (!valid_trim_profile(first,1) || !valid_trim_profile(second,1) || stops.size()<2 || stops.size()>256) return false;
    for (std::size_t i=0;i<stops.size();++i) {
      const auto& stop=stops[i];
      if (!is_uuid_v7(stop.id.text()) || !std::isfinite(stop.offset) || stop.offset<0 || stop.offset>1 ||
          !finite_animation_value(AnimationValue{stop.color}) || !valid_gradient_stop_shape(stop)) return false;
      for(std::size_t j=0;j<i;++j) if(stops[j].id==stop.id) return false;
    }
    return true;
  };
  if(value.role==Particle3DRole::trail) {
    if(!value.look_size_life.empty() || !value.look_opacity_life.empty() || !value.look_color_life.empty())return false;
    return shaping(value.trail_width_profile,value.trail_opacity_profile,value.trail_gradient);
  }
  if(!value.trail_width_profile.empty() || !value.trail_opacity_profile.empty() || !value.trail_gradient.empty())return false;
  if(!particle_3d_has_appearance(value.role))
    return value.look_size_life.empty() && value.look_opacity_life.empty() && value.look_color_life.empty();
  return shaping(value.look_size_life,value.look_opacity_life,value.look_color_life);
}
namespace {
constexpr std::array kObjectLists{
    Particle3DObjectList{Particle3DRole::avoid,kParticle3DAvoidObjectsPrefix,kParticle3DAvoidObjectsHelp,
        &Particle3DIntent::avoid_objects,"particles3d_avoid_objects","avoid_objects","Avoid"},
    Particle3DObjectList{Particle3DRole::surface_follow,kParticle3DSurfaceObjectsPrefix,kParticle3DSurfaceObjectsHelp,
        &Particle3DIntent::surface_objects,"particles3d_surface_objects","surface_objects","Follow Surface"},
    Particle3DObjectList{Particle3DRole::form,kParticle3DFormObjectsPrefix,kParticle3DFormObjectsHelp,
        &Particle3DIntent::form_objects,"particles3d_form_objects","form_objects","Form"}};
}
const Particle3DObjectList* particle_3d_object_list(Particle3DRole role) noexcept {
  for(const auto& list:kObjectLists)if(list.role==role)return &list;
  return nullptr;
}
const Particle3DObjectList* particle_3d_object_list(std::string_view property) noexcept {
  for(const auto& list:kObjectLists)if(property.starts_with(list.prefix))return &list;
  return nullptr;
}
void initialize_particle_3d_appearance(Particle3DIntent& value) {
  value.look_size_life=default_trim_profile();value.look_opacity_life=default_trim_profile();
  value.look_color_life={{make_uuid_v7(),0,{255,255,255,255}},{make_uuid_v7(),1,{255,255,255,255}}};
}
void initialize_particle_3d_trail(Particle3DIntent& value) {
  value.trail_width_profile=default_particle_trail_profile();value.trail_opacity_profile=default_particle_trail_profile();
  value.trail_gradient={{make_uuid_v7(),0,{255,255,255,255}},{make_uuid_v7(),1,{255,255,255,255}}};
}
namespace {
using Owns=bool(*)(Particle3DRole);
constexpr bool system_role(Particle3DRole role){return role==Particle3DRole::system;}
constexpr bool group_role(Particle3DRole role){return role==Particle3DRole::group;}
constexpr bool collide_role(Particle3DRole role){return role==Particle3DRole::collide;}
constexpr bool speed_role(Particle3DRole role){return role==Particle3DRole::speed;}
constexpr bool kill_role(Particle3DRole role){return role==Particle3DRole::kill;}
constexpr bool spin_role(Particle3DRole role){return role==Particle3DRole::spin;}
constexpr bool align_role(Particle3DRole role){return role==Particle3DRole::align;}
constexpr bool follow_role(Particle3DRole role){return role==Particle3DRole::follow;}
constexpr bool sprite_role(Particle3DRole role){return role==Particle3DRole::sprite;}
constexpr bool trail_role(Particle3DRole role){return role==Particle3DRole::trail;}
constexpr bool neighbour_role(Particle3DRole role){return role==Particle3DRole::repel || role==Particle3DRole::flock;}
constexpr bool condition_role(Particle3DRole role){return role==Particle3DRole::condition;}
constexpr bool grid_flow_role(Particle3DRole role){return role==Particle3DRole::grid_flow;}
constexpr bool avoid_role(Particle3DRole role){return role==Particle3DRole::avoid;}
constexpr bool connect_role(Particle3DRole role){return role==Particle3DRole::connect;}
constexpr bool kaleidoscope_role(Particle3DRole role){return role==Particle3DRole::kaleidoscope;}
constexpr bool surface_follow_role(Particle3DRole role){return role==Particle3DRole::surface_follow;}
constexpr bool form_role(Particle3DRole role){return role==Particle3DRole::form;}
const Particle3DIntent* owned(const Document& document,const Uuid& owner,Owns owns) noexcept {
  const auto* group=document.find_group(owner);
  return group && group->particles_3d && owns(group->particles_3d->role)?&*group->particles_3d:nullptr;
}
Particle3DIntent* owned(Document& document,const Uuid& owner,Owns owns) {
  auto* group=find_in<GroupIntent>(document,owner);
  return group && group->particles_3d && owns(group->particles_3d->role)?&*group->particles_3d:nullptr;
}
// A Step text choice stored as an enum member, named by `names`.
template<auto Member,const auto* Names,Owns Role> void choice(AuthoredProperty& p,std::string_view id) {
  p.id=id;p.type=AnimationValueType::text;p.step=true;
  p.read=[](const PropertyBinding&,const Document& document,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
    const auto* value=owned(document,owner,Role);if(!value)return std::nullopt;
    return std::string((*Names)[std::size_t(value->*Member)]);
  };
  p.write=[](const PropertyBinding&,Document& document,const Uuid& owner,const AnimationValue& value) {
    auto* target=owned(document,owner,Role);const auto found=std::ranges::find(*Names,std::get<std::string>(value));
    if(!target || found==Names->end())return false;
    target->*Member=std::remove_cvref_t<decltype(target->*Member)>(found-Names->begin());return true;
  };
}
// One axis of a Kaleidoscope's per-axis mirror choice (Step text).
template<std::size_t Axis> void kaleidoscope_mirror(AuthoredProperty& p,std::string_view id) {
  p.id=id;p.type=AnimationValueType::text;p.step=true;
  p.read=[](const PropertyBinding&,const Document& document,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
    const auto* value=owned(document,owner,kaleidoscope_role);if(!value)return std::nullopt;
    return std::string(kParticle3DKaleidoscopeMirrors[std::size_t(value->kaleidoscope_mirror[Axis])]);
  };
  p.write=[](const PropertyBinding&,Document& document,const Uuid& owner,const AnimationValue& value) {
    auto* target=owned(document,owner,kaleidoscope_role);
    const auto found=std::ranges::find(kParticle3DKaleidoscopeMirrors,std::get<std::string>(value));
    if(!target || found==kParticle3DKaleidoscopeMirrors.end())return false;
    target->kaleidoscope_mirror[Axis]=Particle3DKaleidoscopeMirror(found-kParticle3DKaleidoscopeMirrors.begin());
    return true;
  };
}
// A life or Trail color gradient stop's interpolation (a Step choice) and midpoint.
template<auto Gradient,Owns Role> void stop_shape(AuthoredProperty& interpolation,AuthoredProperty& midpoint,
                                                  std::string_view interpolation_id,std::string_view midpoint_id) {
  interpolation.id=interpolation_id;
  interpolation.type=AnimationValueType::text;
  interpolation.read=[](const PropertyBinding& binding,const Document& doc,const Uuid& owner) noexcept
      ->std::optional<AnimationValue> {
    const auto* value=owned(doc,owner,Role);
    if(!value)return {};
    for(const auto& stop:value->*Gradient)
      if(stop.id==binding.ids[0])return std::string(gradient_stop_interpolation_name(stop.interpolation));
    return {};
  };
  interpolation.write=[](const PropertyBinding& binding,Document& doc,const Uuid& owner,const AnimationValue& value) {
    auto* target=owned(doc,owner,Role);
    const auto parsed=parse_gradient_stop_interpolation(std::get<std::string>(value));
    if(!target || !parsed)return false;
    for(auto& stop:target->*Gradient)
      if(stop.id==binding.ids[0]) {
        stop.interpolation=*parsed;
        return true;
      }
    return false;
  };
  midpoint.id=midpoint_id;
  midpoint.minimum=kGradientMidpointMinimum;
  midpoint.maximum=kGradientMidpointMaximum;
  midpoint.clamp=true;
  midpoint.read=[](const PropertyBinding& binding,const Document& doc,const Uuid& owner) noexcept
      ->std::optional<AnimationValue> {
    const auto* value=owned(doc,owner,Role);
    if(!value)return {};
    for(const auto& stop:value->*Gradient)
      if(stop.id==binding.ids[0])return stop.midpoint;
    return {};
  };
  midpoint.write=[](const PropertyBinding& binding,Document& doc,const Uuid& owner,const AnimationValue& value) {
    auto* target=owned(doc,owner,Role);
    if(!target)return false;
    for(auto& stop:target->*Gradient)
      if(stop.id==binding.ids[0]) {
        stop.midpoint=std::get<double>(value);
        return true;
      }
    return false;
  };
}
template<auto Member,Owns Role> void flag(AuthoredProperty& p,std::string_view id) {
  p.id=id;p.type=AnimationValueType::boolean;p.step=true;
  p.read=[](const PropertyBinding&,const Document& document,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
    const auto* value=owned(document,owner,Role);if(!value)return std::nullopt;
    return value->*Member;
  };
  p.write=[](const PropertyBinding&,Document& document,const Uuid& owner,const AnimationValue& value) {
    auto* target=owned(document,owner,Role);if(!target)return false;
    target->*Member=std::get<bool>(value);return true;
  };
}
}
std::span<const AuthoredProperty> particles_3d_authored_properties() noexcept {
  static const auto properties=[] {
    std::array<AuthoredProperty,kParticle3DNumbers.size()+79> result;
    for(std::size_t i=0;i<kParticle3DNumbers.size();++i) {
      const auto& spec=kParticle3DNumbers[i];
      auto& p=result[i];p.id=spec.id;p.minimum=spec.minimum;p.maximum=spec.maximum;
      p.type=spec.integral?AnimationValueType::integer:AnimationValueType::number;
      p.clamp=true;p.step=spec.integral;p.context=&spec;
      p.read=[](const PropertyBinding& binding,const Document& document,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
        const auto& field=*static_cast<const Particle3DNumber*>(binding.property->context);
        const auto* group=document.find_group(owner);
        if(!group||!group->particles_3d||!particle_3d_property_applies(field,group->particles_3d->role))return std::nullopt;
        const double value=(*group->particles_3d).*field.member;
        return field.integral?AnimationValue{std::int64_t(value)}:AnimationValue{value};
      };
      p.write=[](const PropertyBinding& binding,Document& document,const Uuid& owner,const AnimationValue& value) {
        const auto& field=*static_cast<const Particle3DNumber*>(binding.property->context);
        auto* group=find_in<GroupIntent>(document,owner);
        if(!group||!group->particles_3d||!particle_3d_property_applies(field,group->particles_3d->role))return false;
        (*group->particles_3d).*field.member=std::clamp(field.integral?double(std::get<std::int64_t>(value)):std::get<double>(value),field.minimum,field.maximum);
        return true;
      };
    }
    auto* next=result.data()+kParticle3DNumbers.size();
    auto& space=*next++;space.id=kParticle3DSpace;space.minimum=0;space.maximum=1;
    space.type=AnimationValueType::integer;space.step=true;
    space.read=[](const PropertyBinding&,const Document& document,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
      const auto* value=owned(document,owner,system_role);if(!value)return std::nullopt;
      return std::int64_t(value->space);
    };
    space.write=[](const PropertyBinding&,Document& document,const Uuid& owner,const AnimationValue& value) {
      auto* target=owned(document,owner,system_role);if(!target)return false;
      target->space=Particle3DSpace(std::get<std::int64_t>(value));return true;
    };
    choice<&Particle3DIntent::look_shape,&kParticle3DShapes,particle_3d_has_appearance>(*next++,kParticle3DShape);
    choice<&Particle3DIntent::look_blend,&kParticle3DBlends,particle_3d_has_appearance>(*next++,kParticle3DBlend);
    choice<&Particle3DIntent::sprite_pick,&kParticle3DSpritePicks,particle_3d_has_appearance>(*next++,kParticle3DSpritePick);
    choice<&Particle3DIntent::emitter_shape,&kParticle3DEmitterShapes,particle_3d_emitter>(*next++,kParticle3DEmitterShape);
    choice<&Particle3DIntent::emit_from,&kParticle3DEmitFroms,particle_3d_emitter>(*next++,kParticle3DEmitFrom);
    choice<&Particle3DIntent::distribution,&kParticle3DDistributions,particle_3d_emitter>(*next++,kParticle3DDistribution);
    choice<&Particle3DIntent::direction,&kParticle3DDirections,particle_3d_emitter>(*next++,kParticle3DDirection);
    choice<&Particle3DIntent::emission,&kParticle3DEmissions,particle_3d_emitter>(*next++,kParticle3DEmission);
    flag<&Particle3DIntent::inherit_color,particle_3d_emitter>(*next++,kParticle3DInheritColor);
    choice<&Particle3DIntent::image_weight,&kParticle3DImageWeights,particle_3d_emitter>(*next++,kParticle3DImageWeight);
    choice<&Particle3DIntent::object_emit,&kParticle3DObjectEmits,particle_3d_emitter>(*next++,kParticle3DObjectEmit);
    choice<&Particle3DIntent::object_fill,&kParticle3DObjectFills,particle_3d_emitter>(*next++,kParticle3DObjectFill);
    choice<&Particle3DIntent::shutter,&kParticle3DShutters,system_role>(*next++,kParticle3DShutter);
    flag<&Particle3DIntent::cache,system_role>(*next++,kParticle3DCache);
    choice<&Particle3DIntent::cache_retime,&kParticle3DCacheRetimes,system_role>(*next++,kParticle3DCacheRetime);
    choice<&Particle3DIntent::cache_outside,&kParticle3DCacheOutsides,system_role>(*next++,kParticle3DCacheOutside);
    choice<&Particle3DIntent::collide_shape,&kParticle3DColliderShapes,collide_role>(*next++,kParticle3DColliderShape);
    choice<&Particle3DIntent::collide_side,&kParticle3DCollideSides,collide_role>(*next++,kParticle3DCollideSide);
    choice<&Particle3DIntent::collision,&kParticle3DCollisions,collide_role>(*next++,kParticle3DCollision);
    choice<&Particle3DIntent::speed_mode,&kParticle3DSpeedModes,speed_role>(*next++,kParticle3DSpeedMode);
    choice<&Particle3DIntent::kill_mode,&kParticle3DKillModes,kill_role>(*next++,kParticle3DKillMode);
    choice<&Particle3DIntent::kill_shape,&kParticle3DColliderShapes,kill_role>(*next++,kParticle3DKillShape);
    choice<&Particle3DIntent::kill_side,&kParticle3DCollideSides,kill_role>(*next++,kParticle3DKillSide);
    choice<&Particle3DIntent::spin_axis,&kParticle3DSpinAxes,spin_role>(*next++,kParticle3DSpinAxis);
    choice<&Particle3DIntent::align_axis,&kParticle3DAlignAxes,align_role>(*next++,kParticle3DAlignAxis);
    choice<&Particle3DIntent::follow_end,&kParticle3DFollowEnds,follow_role>(*next++,kParticle3DFollowEnd);
    choice<&Particle3DIntent::sprite_timing,&kParticle3DSpriteTimings,sprite_role>(*next++,kParticle3DSpriteTiming);
    choice<&Particle3DIntent::trail_blend,&kParticle3DBlends,trail_role>(*next++,kParticle3DTrailBlend);
    choice<&Particle3DIntent::trail_color,&kParticle3DTrailColors,trail_role>(*next++,kParticle3DTrailColor);
    choice<&Particle3DIntent::neighbour_mode,&kParticle3DNeighbourModes,neighbour_role>(*next++,kParticle3DNeighbourMode);
    choice<&Particle3DIntent::neighbours,&kParticle3DNeighbourScopes,neighbour_role>(*next++,kParticle3DNeighbours);
    choice<&Particle3DIntent::condition_property,&kParticle3DConditionProperties,condition_role>(*next++,kParticle3DConditionProperty);
    choice<&Particle3DIntent::condition_extract,&kParticle3DExtracts,condition_role>(*next++,kParticle3DConditionExtract);
    choice<&Particle3DIntent::condition_comparison,&kParticle3DComparisons,condition_role>(*next++,kParticle3DConditionComparison);
    choice<&Particle3DIntent::condition_combine,&kParticle3DCombines,condition_role>(*next++,kParticle3DConditionCombine);
    flag<&Particle3DIntent::condition_bypass,condition_role>(*next++,kParticle3DConditionBypass);
    choice<&Particle3DIntent::grid_change,&kParticle3DGridChanges,grid_flow_role>(*next++,kParticle3DGridChange);
    choice<&Particle3DIntent::grid_plane,&kParticle3DGridPlanes,grid_flow_role>(*next++,kParticle3DGridPlane);
    choice<&Particle3DIntent::grid_turn,&kParticle3DGridTurns,grid_flow_role>(*next++,kParticle3DGridTurn);
    flag<&Particle3DIntent::grid_snap,grid_flow_role>(*next++,kParticle3DGridSnap);
    choice<&Particle3DIntent::avoid_response,&kParticle3DAvoidResponses,avoid_role>(*next++,kParticle3DAvoidResponse);
    choice<&Particle3DIntent::avoid_blocked,&kParticle3DAvoidBlockedModes,avoid_role>(*next++,kParticle3DAvoidBlocked);
    flag<&Particle3DIntent::avoid_own,avoid_role>(*next++,kParticle3DAvoidOwn);
    flag<&Particle3DIntent::avoid_trails,avoid_role>(*next++,kParticle3DAvoidTrails);
    flag<&Particle3DIntent::surface_movement,surface_follow_role>(*next++,kParticle3DSurfaceMovement);
    flag<&Particle3DIntent::surface_separate,surface_follow_role>(*next++,kParticle3DSurfaceSeparate);
    choice<&Particle3DIntent::form_operation,&kParticle3DFormOperations,form_role>(*next++,kParticle3DFormOperation);
    choice<&Particle3DIntent::form_distribution,&kParticle3DFormDistributions,form_role>(*next++,kParticle3DFormDistribution);
    choice<&Particle3DIntent::form_approach,&kParticle3DFormApproaches,form_role>(*next++,kParticle3DFormApproach);
    choice<&Particle3DIntent::form_arrival,&kParticle3DFormArrivals,form_role>(*next++,kParticle3DFormArrival);
    flag<&Particle3DIntent::form_braking,form_role>(*next++,kParticle3DFormBraking);
    flag<&Particle3DIntent::form_align,form_role>(*next++,kParticle3DFormAlign);
    choice<&Particle3DIntent::connect_blend,&kParticle3DBlends,connect_role>(*next++,kParticle3DConnectBlend);
    choice<&Particle3DIntent::connect_color_mode,&kParticle3DConnectColors,connect_role>(*next++,kParticle3DConnectColor);
    flag<&Particle3DIntent::connect_fade,connect_role>(*next++,kParticle3DConnectFade);
    auto& connect_color=*next++;connect_color.id=kParticle3DConnectLineColor;connect_color.type=AnimationValueType::color;
    connect_color.read=[](const PropertyBinding&,const Document& document,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
      const auto* value=owned(document,owner,connect_role);if(!value)return std::nullopt;
      return value->connect_color;
    };
    connect_color.write=[](const PropertyBinding&,Document& document,const Uuid& owner,const AnimationValue& value) {
      auto* target=owned(document,owner,connect_role);if(!target)return false;
      target->connect_color=std::get<Color>(value);return true;
    };
    kaleidoscope_mirror<0>(*next++,kParticle3DKaleidoscopeMirrorX);
    kaleidoscope_mirror<1>(*next++,kParticle3DKaleidoscopeMirrorY);
    kaleidoscope_mirror<2>(*next++,kParticle3DKaleidoscopeMirrorZ);
    choice<&Particle3DIntent::kaleidoscope_radial,&kParticle3DKaleidoscopeRadials,kaleidoscope_role>(*next++,kParticle3DKaleidoscopeRadial);
    choice<&Particle3DIntent::kaleidoscope_axis,&kParticle3DKaleidoscopeAxes,kaleidoscope_role>(*next++,kParticle3DKaleidoscopeAxis);
    flag<&Particle3DIntent::kaleidoscope_alternate,kaleidoscope_role>(*next++,kParticle3DKaleidoscopeAlternate);
    flag<&Particle3DIntent::visibility,system_role>(*next++,kParticle3DVisibility);
    flag<&Particle3DIntent::motion_blur,system_role>(*next++,kParticle3DMotionBlur);
    flag<&Particle3DIntent::fog,system_role>(*next++,kParticle3DFog);
    auto& fog_color=*next++;fog_color.id=kParticle3DFogColor;fog_color.type=AnimationValueType::color;
    fog_color.read=[](const PropertyBinding&,const Document& document,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
      const auto* value=owned(document,owner,system_role);if(!value)return std::nullopt;
      return value->fog_color;
    };
    fog_color.write=[](const PropertyBinding&,Document& document,const Uuid& owner,const AnimationValue& value) {
      auto* target=owned(document,owner,system_role);if(!target)return false;
      target->fog_color=std::get<Color>(value);return true;
    };
    flag<&Particle3DIntent::override_appearance,group_role>(*next++,kParticle3DOverrideAppearance);
    flag<&Particle3DIntent::cast_shadows,particle_3d_has_appearance>(*next++,kParticle3DCastShadows);
    flag<&Particle3DIntent::receive_shadows,particle_3d_has_appearance>(*next++,kParticle3DReceiveShadows);
    auto& color=*next++;color.id=kParticle3DColor;color.type=AnimationValueType::color;
    color.read=[](const PropertyBinding&,const Document& document,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
      const auto* value=owned(document,owner,particle_3d_has_appearance);if(!value)return std::nullopt;
      return value->look_color;
    };
    color.write=[](const PropertyBinding&,Document& document,const Uuid& owner,const AnimationValue& value) {
      auto* target=owned(document,owner,particle_3d_has_appearance);if(!target)return false;
      target->look_color=std::get<Color>(value);return true;
    };
    auto& offset=*next++;
    offset.id="particles3d.look_life.stop.*.offset";offset.minimum=0;offset.maximum=1;offset.clamp=true;
    offset.read=[](const PropertyBinding& binding,const Document& doc,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
      const auto* value=owned(doc,owner,particle_3d_has_appearance);if(!value)return {};
      for(const auto& stop:value->look_color_life) if(stop.id==binding.ids[0])return stop.offset;
      return {};
    };
    offset.write=[](const PropertyBinding& binding,Document& doc,const Uuid& owner,const AnimationValue& value) {
      auto* target=owned(doc,owner,particle_3d_has_appearance);if(!target)return false;
      for(auto& stop:target->look_color_life) if(stop.id==binding.ids[0]) {stop.offset=std::get<double>(value);return true;}
      return false;
    };
    auto& stop_color=*next++;stop_color.id="particles3d.look_life.stop.*.color";stop_color.type=AnimationValueType::color;
    stop_color.read=[](const PropertyBinding& binding,const Document& doc,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
      const auto* value=owned(doc,owner,particle_3d_has_appearance);if(!value)return {};
      for(const auto& stop:value->look_color_life) if(stop.id==binding.ids[0])return stop.color;
      return {};
    };
    stop_color.write=[](const PropertyBinding& binding,Document& doc,const Uuid& owner,const AnimationValue& value) {
      auto* target=owned(doc,owner,particle_3d_has_appearance);if(!target)return false;
      for(auto& stop:target->look_color_life) if(stop.id==binding.ids[0]) {stop.color=std::get<Color>(value);return true;}
      return false;
    };
    auto& trail_offset=*next++;
    trail_offset.id="particles3d.trail_gradient.stop.*.offset";trail_offset.minimum=0;trail_offset.maximum=1;trail_offset.clamp=true;
    trail_offset.read=[](const PropertyBinding& binding,const Document& doc,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
      const auto* value=owned(doc,owner,trail_role);if(!value)return {};
      for(const auto& stop:value->trail_gradient) if(stop.id==binding.ids[0])return stop.offset;
      return {};
    };
    trail_offset.write=[](const PropertyBinding& binding,Document& doc,const Uuid& owner,const AnimationValue& value) {
      auto* target=owned(doc,owner,trail_role);if(!target)return false;
      for(auto& stop:target->trail_gradient) if(stop.id==binding.ids[0]) {stop.offset=std::get<double>(value);return true;}
      return false;
    };
    auto& trail_color=*next++;trail_color.id="particles3d.trail_gradient.stop.*.color";trail_color.type=AnimationValueType::color;
    trail_color.read=[](const PropertyBinding& binding,const Document& doc,const Uuid& owner) noexcept ->std::optional<AnimationValue> {
      const auto* value=owned(doc,owner,trail_role);if(!value)return {};
      for(const auto& stop:value->trail_gradient) if(stop.id==binding.ids[0])return stop.color;
      return {};
    };
    trail_color.write=[](const PropertyBinding& binding,Document& doc,const Uuid& owner,const AnimationValue& value) {
      auto* target=owned(doc,owner,trail_role);if(!target)return false;
      for(auto& stop:target->trail_gradient) if(stop.id==binding.ids[0]) {stop.color=std::get<Color>(value);return true;}
      return false;
    };
    auto& life_interpolation=*next++;
    auto& life_midpoint=*next++;
    stop_shape<&Particle3DIntent::look_color_life,particle_3d_has_appearance>(life_interpolation,life_midpoint,
        "particles3d.look_life.stop.*.interpolation","particles3d.look_life.stop.*.midpoint");
    auto& trail_interpolation=*next++;
    auto& trail_midpoint=*next++;
    stop_shape<&Particle3DIntent::trail_gradient,trail_role>(trail_interpolation,trail_midpoint,
        "particles3d.trail_gradient.stop.*.interpolation","particles3d.trail_gradient.stop.*.midpoint");
    return result;
  }();
  return properties;
}
} // namespace vecto::core
