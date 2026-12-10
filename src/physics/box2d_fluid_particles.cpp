#include "box2d_fluid.hpp"
#include "flip_fluid_internal.hpp"
#include <box2d/box2d.h>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_set>

namespace vecto::core {
using namespace physics::flip;
std::uint64_t fluid_particle_id(const ParticleIdentity& id) noexcept {
  // SplitMix64 over the interned stream prefix and birth ordinal.
  std::uint64_t value=(id.origin?id.origin->graph_prefix:0)^(id.ordinal*0x9E3779B97F4A7C15ULL);
  value=(value^(value>>30))*0xBF58476D1CE4E5B9ULL;value=(value^(value>>27))*0x94D049BB133111EBULL;
  return (value^(value>>31))|kFluidEmittedParticleBit;
}
namespace {
// Runtime particles are metres relative to the world origin with y down;
// domain particles are metres relative to the tank corner with y up.
Point tank_point(const SpatialPoint& p,Point origin){return {p.x-origin.x,-p.y-origin.y};}
double grain_area(const Particle& p,double units,double spacing) {
  const double radius=p.prototype?p.prototype->circle_radius*std::abs(p.scale)/units:0;
  return radius>0?std::min(std::numbers::pi*radius*radius,1e6):spacing*spacing;
}
} // namespace
void Box2dFluid::absorb(std::span<const Population> populations,double tick_seconds) {
  if(populations.empty())return;
  const auto origin=domain().metric_origin;const double units=definition_.world.units_per_meter;
  const auto gravity=[&]{const auto g=b2World_GetGravity(world_);return Point{g.x,g.y};}();
  const double width=settings_.columns*settings_.cell_size,height=settings_.rows*settings_.cell_size;
  const double margin=settings_.cell_size*1e-3;
  std::vector<PhysicsFluidParticle> next;next.reserve(particles_->size());
  for(const auto& p:*particles_)if(!(p.id&kFluidEmittedParticleBit))next.push_back(p);
  std::optional<Boundaries> solids;
  std::unordered_map<std::uint64_t,Point> written;
  // Solves keep particle order, so the previous absorb's indices still hold.
  const auto previous=std::move(emitted_);emitted_.clear();
  if(enabled_)for(const auto& population:populations)for(auto& p:population.particles) {
    const auto id=fluid_particle_id(p.id);
    const auto position=tank_point(p.position,origin);
    const Point velocity{p.velocity.x,-p.velocity.y};
    const auto existing=previous.find(id);
    PhysicsFluidParticle grain;
    if(existing!=previous.end()&&existing->second<particles_->size()&&(*particles_)[existing->second].id==id) {
      grain=(*particles_)[existing->second];
      // Forces, Fields and impulses of this tick reach the grain through the
      // runtime velocity change since the last write-back.
      if(const auto before=written_.find(id);before!=written_.end()) {
        Point delta=sub(velocity,before->second);
        if(population.document_gravity)delta=sub(delta,mul(gravity,tick_seconds));
        grain.velocity=add(grain.velocity,delta);
      }
    } else {
      if(!(position.x>margin&&position.y>margin&&position.x<width-margin&&position.y<height-margin))continue;
      if(next.size()>=kFluidMaxParticles)continue;
      if(!solids)solids=capture_boundaries(0);
      if(std::ranges::any_of(solids->polygons,[&](const auto& polygon){return contains(polygon,position,margin);}))continue;
      grain.position = off_grid(position);
      grain.velocity = population.document_gravity
          ? sub(velocity, mul(gravity, tick_seconds))
          : velocity;
      grain.id = id;
      grain.angle = -p.rotation;
    }
    grain.area=grain_area(p,units,settings_.cell_size*.5);
    emitted_[id]=next.size();written[id]=grain.velocity;next.push_back(grain);
  }
  written_=std::move(written);
  particles_=std::make_shared<const std::vector<PhysicsFluidParticle>>(std::move(next));
}
void Box2dFluid::prune(std::span<const Population> populations) {
  if(emitted_.empty())return;
  std::unordered_set<std::uint64_t> live;
  for(const auto& population:populations)for(const auto& p:population.particles)live.insert(fluid_particle_id(p.id));
  if(std::ranges::all_of(emitted_,[&](const auto& entry){return live.contains(entry.first);}))return;
  std::vector<PhysicsFluidParticle> next;next.reserve(particles_->size());emitted_.clear();
  for(const auto& p:*particles_) {
    if(p.id&kFluidEmittedParticleBit) {
      if(!live.contains(p.id)){written_.erase(p.id);continue;}
      emitted_[p.id]=next.size();
    }
    next.push_back(p);
  }
  particles_=std::make_shared<const std::vector<PhysicsFluidParticle>>(std::move(next));
}
void Box2dFluid::release(std::span<const Population> populations,double tick_seconds) {
  if(emitted_.empty()&&departed_.empty())return;
  const auto origin=domain().metric_origin;
  const auto& grains=*particles_;
  for(const auto& population:populations)for(auto& p:population.particles) {
    const auto id=fluid_particle_id(p.id);
    const PhysicsFluidParticle* grain{};
    if(const auto found=emitted_.find(id);found!=emitted_.end()&&found->second<grains.size()&&grains[found->second].id==id) {
      grain=&grains[found->second];written_[id]=grain->velocity;
    } else if(const auto left=departed_.find(id);left!=departed_.end())grain=&left->second;
    if(!grain)continue;
    p.position={grain->position.x+origin.x,-(grain->position.y+origin.y),p.position.z};
    p.velocity={grain->velocity.x,-grain->velocity.y,0};
    const double rotation=-grain->angle;
    p.angular_velocity=tick_seconds>0?(rotation-p.rotation)/tick_seconds:0;p.rotation=rotation;
  }
  // Outside the tank the runtime moves them; one that falls back in rejoins as a new grain.
  departed_.clear();
}
void Box2dFluid::leave_open_sides(std::vector<PhysicsFluidParticle>& particles) {
  if(std::ranges::all_of(particles,[&](const auto& p){return inside_tank(settings_,p.position);}))return;
  std::erase_if(particles,[&](const auto& p) {
    if(inside_tank(settings_,p.position))return false;
    if(p.id&kFluidEmittedParticleBit){departed_[p.id]=p;written_.erase(p.id);}
    return true;
  });
  emitted_.clear();
  for(std::size_t i=0;i<particles.size();++i)if(particles[i].id&kFluidEmittedParticleBit)emitted_[particles[i].id]=i;
}
} // namespace vecto::core
