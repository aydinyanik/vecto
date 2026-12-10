#include "vecto/core/document.hpp"
#include "vecto/core/physics_force_animation.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/particles_3d.hpp"
#include <algorithm>
#include <cmath>
#include <set>

namespace vecto::core {
namespace {
template <class F> match_const_t<F, double>* force_number_in(F& f,std::string_view p) noexcept {
  for(std::size_t i=0;i<kForceProperties.size();++i)if(p==kForceProperties[i])return force_number_at(f,i);
  return nullptr;
}
}  // namespace
double* force_number(PhysicsForceIntent& f,std::string_view p) noexcept { return force_number_in(f,p); }
const double* force_number(const PhysicsForceIntent& f,std::string_view p) noexcept { return force_number_in(f,p); }
std::string_view force_kind_name(ForceKind kind) noexcept {
  constexpr std::string_view names[]{"Directional Force","Acceleration","Wind","Drag","Torque","Turbulence","Attractor / Repeller","Vortex","Impulse Clip"};
  return unsigned(kind)<kForceKindCount?names[unsigned(kind)]:std::string_view{};
}
bool valid_force(const PhysicsForceIntent& f) noexcept {
  const auto bounded=[](double x,double a,double b){return std::isfinite(x)&&x>=a&&x<=b;};
  for(double v:{f.transform.position.x,f.transform.position.y,f.transform.rotation,
      f.transform.scale.x,f.transform.scale.y,f.transform.origin.x,f.transform.origin.y})if(!std::isfinite(v))return false;
  if(f.transform.affine)for(double v:*f.transform.affine)if(!std::isfinite(v))return false;
  if(force_kind_name(f.kind).empty()||unsigned(f.turbulence_mode)>=kTurbulenceModeNames.size()||!bounded(f.magnitude,-1e6,1e6)||
      !bounded(f.direction.x,-1,1)||!bounded(f.direction.y,-1,1)||
      !bounded(f.velocity.x,-100,100)||!bounded(f.velocity.y,-100,100)||
      !bounded(f.direction_z,-1,1)||!bounded(f.velocity_z,-100,100)||
      !bounded(f.drag_rate,0,100)||!bounded(f.acceleration_cap,0,1000)||
       !bounded(f.noise.speed,-30,30)||
        !bounded(f.core_radius,.01,1000)||!bounded(f.range,.01,1000)||!bounded(f.radial_acceleration,-1000,1000)||
       !bounded(f.event_frame,-1e9,1e9)||!bounded(f.angular_impulse,-1e6,1e6)||
      !valid_scalar_noise_settings(f.noise)||f.targets.size()>2048||!valid_field_layers(f.fields)||f.exclusions.size()>2048)
    return false;
  const auto [lo,hi]=force_range(f.kind,kForceProperties[0]);
  if(!bounded(f.magnitude,lo,hi))return false;
  std::set<std::string> owners;
  for(const auto& t:f.targets) {
    if(t.owner.text().empty()||!owners.insert(t.owner.text()).second||unsigned(t.application)>2||
        !bounded(t.point.x,-1e6,1e6)||!bounded(t.point.y,-1e6,1e6)||!bounded(t.multiplier,0,10))return false;
  }
  return true;
}
const PhysicsForceIntent* PhysicsFamily::find_physics_force(const Uuid& id) const noexcept {
  return doc().indexed(doc().physics_forces_, id);
}
Uuid PhysicsFamily::create_physics_force(const HierarchyTarget& target,PhysicsForceIntent value) {
  const auto* board=doc().find_artboard(target.artboard);
  if(!board||board->locks.contains(LockScope::hierarchy)||!valid_force(value)||
      (target.parent&&(doc().find_instance(*target.parent)||doc().effective_lock(*target.parent,LockScope::hierarchy,true))))return {};
  value.id=make_uuid_v7();value.parent.reset();value.children.clear();
  doc().append(doc().physics_forces_, value);
  if(!doc().attach(value.id,target)){doc().pop_back(doc().physics_forces_);return {};}
  doc().mark_changed({value.id},true);return value.id;
}
bool PhysicsFamily::replace_physics_force(PhysicsForceIntent value) {
  auto* old = doc().mutable_find<PhysicsForceIntent>(value.id);
  if(!old||old->parent!=value.parent||old->children!=value.children||!valid_force(value)||
      doc().effective_lock(value.id,LockScope::transform))return false;
  if(*old==value)return true;
  for(const auto& target:value.targets)if((particle_physics_owner(doc(),target.owner)||is_particle_3d_target(doc(),target.owner))&&
      (target.application!=ForceApplication::center||target.tag))return false;
  for(const auto& track:doc().base_animation_tracks())if(track.owner==value.id&&track.property.starts_with(kForceTargetPrefix)&&
      !force_setting_base(value,track.property))return false;
  *old=std::move(value);doc().mark_changed({old->id},false);return true;
}
} // namespace vecto::core
