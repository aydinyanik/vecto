#pragma once
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/physics_force.hpp"

namespace vecto::core {
inline constexpr std::string_view kForceNoisePrefix="physics.force.noise.";
// Noise remap point tracks (profile.force-noise-remap.point.<id>.<field>).
inline constexpr std::string_view kForceNoiseRemapPrefix="profile.force-noise-remap.";
inline constexpr std::string_view kForceAllBodies="physics.force.all_bodies";
inline constexpr std::string_view kForceLocalDirection="physics.force.local_direction";
inline constexpr std::string_view kForceTargetPrefix="physics.force.target.";

inline constexpr double kForceTargetPointLimit=1e6,kForceTargetMultiplierLimit=10;

inline std::string force_target_property(const Uuid& target,std::string_view field) {
  return std::string(kForceTargetPrefix)+target.text()+"."+std::string(field);
}
// Target membership is structural. Its unique owner UUID, never its row, names
// the four animatable site values; hierarchy copies remap internal target UUIDs.
template<class Force,class Visitor>
bool visit_force_setting(Force& force,std::string_view property,Visitor&& visit) {
  if(property==kForceAllBodies)return visit(force.all_bodies,0.,1.);
  if(property==kForceLocalDirection)return visit(force.local_direction,0.,1.);
  if(property==kForceTurbulenceMode)return visit(force.turbulence_mode,0.,double(TurbulenceMode::curl));
  if(!property.starts_with(kForceTargetPrefix))return false;
  const auto tail=property.substr(kForceTargetPrefix.size());
  if(tail.size()<38||tail[36]!='.'||!is_uuid_v7(tail.substr(0,36)))return false;
  const auto target=std::ranges::find_if(force.targets,[&](const auto& t){return t.owner.text()==tail.substr(0,36);});
  if(target==force.targets.end())return false;
  const auto field=tail.substr(37);
  if(field=="application")return visit(target->application,0.,double(ForceApplication::selected_anchors));
  if(field=="point_x")return visit(target->point.x,-kForceTargetPointLimit,kForceTargetPointLimit);
  if(field=="point_y")return visit(target->point.y,-kForceTargetPointLimit,kForceTargetPointLimit);
  if(field=="multiplier")return visit(target->multiplier,0.,kForceTargetMultiplierLimit);
  return false;
}
inline std::optional<AnimationValue> force_setting_base(const PhysicsForceIntent& force,std::string_view property) {
  std::optional<AnimationValue> result;
  visit_force_setting(force,property,[&](const auto& member,double,double) {
    if constexpr(std::is_enum_v<std::remove_cvref_t<decltype(member)>>)result=std::int64_t(member);
    else result=member;
    return true;
  });
  return result;
}
inline bool apply_force_setting(PhysicsForceIntent& force,std::string_view property,const AnimationValue& value,bool sampled=true) {
  return visit_force_setting(force,property,[&](auto& member,double low,double high) {
    using T=std::remove_cvref_t<decltype(member)>;
    if constexpr(std::is_same_v<T,bool>) {
      const auto* v=std::get_if<bool>(&value);if(!v)return false;member=*v;
    } else if constexpr(std::is_enum_v<T>) {
      const auto* v=std::get_if<std::int64_t>(&value);if(!v||*v<low||*v>high)return false;member=static_cast<T>(*v);
    } else {
      const auto* v=std::get_if<double>(&value);
      if(!v||!std::isfinite(*v)||(!sampled&&(*v<low||*v>high)))return false;
      member=std::clamp(*v,low,high);
    }
    return true;
  });
}

// W keeps its existing force channel. Turbulence is always three-dimensional;
// use_w and the unexposed remap topology are not separate authored controls.
inline std::string_view force_noise_animation_field(std::string_view property) {
  if(!property.starts_with(kForceNoisePrefix))return {};
  const auto field=property.substr(kForceNoisePrefix.size());
  if(field=="w"||field=="speed"||field=="use_w"||field.starts_with("remap."))return {};
  return field;
}
} // namespace vecto::core
