#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/document_intents.hpp"
#include <cmath>

namespace vecto::core {
inline bool particle_physics_owner(const Document& doc,const Uuid& owner) {
  const auto* generator=doc.find_generate_modifier(owner);
  return generator&&generator->kind==GenerateModifierKind::particle_system;
}
inline bool particle_physics_source(const Document& doc,const Uuid& owner) {
  for(auto parent=doc.parent_of(owner);parent;parent=doc.parent_of(*parent))
    if(particle_physics_owner(doc,*parent))return true;
  return false;
}
inline constexpr std::array<std::string_view,11> kParticlePhysicsProperties{
    "physics.enabled","physics.density","physics.friction","physics.restitution",
    "physics.fixed_rotation","physics.allow_sleep","physics.bullet","physics.collision_shape",
    "physics.collision_tolerance","physics.collision_category","physics.collision_mask"};
inline const PhysicsNumber* particle_physics_number(std::string_view property) {
  for(const auto index:{0,1,2,9,14,15})if(kPhysicsNumbers[index].id==property)return &kPhysicsNumbers[index];
  return nullptr;
}
inline bool particle_physics_integral(std::string_view property) {
  return property=="physics.collision_category"||property=="physics.collision_mask";
}
inline std::optional<AnimationValue> particle_physics_value(const RigidBodyIntent& body,std::string_view property) {
  if(property=="physics.enabled")return body.enabled;
  if(property=="physics.fixed_rotation")return body.fixed_rotation;
  if(property=="physics.allow_sleep")return body.allow_sleep;
  if(property=="physics.bullet")return body.bullet;
  if(property=="physics.collision_shape")return std::int64_t(body.collision_shape);
  if(const auto* number=particle_physics_number(property)) {
    if(particle_physics_integral(property))return std::int64_t(body.*number->member);
    return body.*number->member;
  }
  return {};
}
inline bool set_particle_physics_value(RigidBodyIntent& body,std::string_view property,const AnimationValue& value) {
  if(const auto* number=particle_physics_number(property)) {
    double v{};
    if(particle_physics_integral(property)) {
      const auto* integer=std::get_if<std::int64_t>(&value);if(!integer)return false;v=double(*integer);
    } else {const auto* scalar=std::get_if<double>(&value);if(!scalar)return false;v=*scalar;}
    if(!std::isfinite(v)||v<number->minimum||v>number->maximum)return false;
    body.*number->member=v;return true;
  }
  if(property=="physics.collision_shape") {
    const auto* mode=std::get_if<std::int64_t>(&value);if(!mode||*mode<0||*mode>1)return false;
    body.collision_shape=CollisionShapeMode(*mode);return true;
  }
  const auto* flag=std::get_if<bool>(&value);if(!flag)return false;
  if(property=="physics.enabled")body.enabled=*flag;
  else if(property=="physics.fixed_rotation")body.fixed_rotation=*flag;
  else if(property=="physics.allow_sleep")body.allow_sleep=*flag;
  else if(property=="physics.bullet")body.bullet=*flag;
  else return false;
  return true;
}
} // namespace vecto::core
