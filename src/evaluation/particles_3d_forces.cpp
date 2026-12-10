#include "particles_3d_forces.hpp"
#include "particles_3d_fields.hpp"
#include "particles_3d_operators.hpp"
#include "scalar_noise_evaluator.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/physics_force_animation.hpp"
#include "vecto/core/physics.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::core {
Particle3DForceSampler::Particle3DForceSampler(const Document& document,const Uuid& system):document_(document),system_(system) {
  board_=document.owning_artboard(system);
  if(!board_) return;
  const auto* world=document.physics.physics_world(board_->id);
  units_=world?world->units_per_meter:100.;
  std::vector<const PhysicsForceIntent*> ordered;
  for(const auto& force:document.physics.physics_forces())
    if(std::ranges::find(force.exclusions,system)==force.exclusions.end() && document.owning_artboard(force.id)==board_)
      ordered.push_back(&force);
  std::ranges::sort(ordered,{},[](const auto* force){return force->id.text();});
  for(const auto* force:ordered) {
    auto conditions=particle_3d_condition_chain(document,force->id);
    std::optional<Uuid> scope, owner;
    if(!conditions.empty())for(auto id=document.parent_of(force->id);id;id=document.parent_of(*id)) {
      const auto* group=document.find_group(*id);
      if(!group || !group->particles_3d)continue;
      if(group->particles_3d->role==Particle3DRole::system){owner=*id;break;}
      if(!scope && group->particles_3d->role==Particle3DRole::group)scope=*id;
    }
    if(!conditions.empty() && owner!=system)continue;
    auto& source=sources_.emplace_back();source.force=force;
    source.conditions=std::move(conditions);source.condition_scope=scope;
    for(const auto& track:document.raw_only_animation_tracks())
      if(track.owner==force->id && track.enabled)source.tracks.push_back(&track);
    for(auto id=document.parent_of(force->id);id;id=document.parent_of(*id)) {
      const auto* track=document.find_raw_only_animation_track(*id,kNodeEnabled);
      source.ancestors.emplace_back(*id,track && track->enabled?track:nullptr);
    }
    for(auto id=std::optional{force->id};id;id=document.parent_of(*id))
      for(const auto& track:document.raw_only_animation_tracks())
        if(track.owner==*id && track.enabled &&
            (track.property.starts_with("transform.") || track.property.starts_with("spatial.")))
          source.placement_tracks.push_back(&track);
  }
}
Particle3DForceTick Particle3DForceSampler::sample(SpatialPoint origin,double frame,double step_seconds,
    const std::vector<Uuid>& groups,const Particle3DOperatorSampler* operators,
    Particle3DFieldCompiler* fields,Particle3DCoordinateFrame* step) {
  Particle3DForceTick result;
  if(!board_) return result;
  const auto& document=document_;const auto& system=system_;const auto* board=board_;const double units=units_;
  for(auto& source:sources_) {
    const auto& base=*source.force;
    auto force=base;
    force.noise.use_w=true; // Force turbulence always samples the evolving volume signal.
    for(const auto* animated:source.tracks) {
      const auto& track=*animated;
      const auto value=sample_track(track,frame);if(!value)continue;
      if(auto* number=force_number(force,track.property)) {
        if(const auto* v=std::get_if<double>(&*value)) {
          const auto [low,high]=force_range(force.kind,track.property);*number=std::clamp(*v,low,high);
        }
      } else if(track.property==kNodeEnabled) {
        if(const auto* v=std::get_if<bool>(&*value))force.enabled=*v;
      } else if(track.property==kForceKind) {
        if(const auto* v=std::get_if<std::int64_t>(&*value);v && *v>=0 && *v<kForceKindCount)
          force.kind=ForceKind(*v);
      } else if(track.property.starts_with(kForceNoiseRemapPrefix)) {
        apply_noise_animation_value(force.noise,"remap."+track.property.substr(kForceNoiseRemapPrefix.size()),*value,true);
      } else if(!apply_force_setting(force,track.property,*value))
        apply_noise_animation_value(force.noise,force_noise_animation_field(track.property),*value);
    }
    bool enabled=force.enabled;
    for(auto ancestor=source.ancestors.begin();ancestor!=source.ancestors.end() && enabled;++ancestor) {
      enabled=document.enabled_of(ancestor->first).value_or(true);
      if(ancestor->second)
        if(const auto value=sample_track(*ancestor->second,frame))
          if(const auto* flag=std::get_if<bool>(&*value))enabled=*flag;
    }
    if(!enabled)continue;
    std::vector<float> weights(groups.size());
    const auto all=std::ranges::find(force.targets,system,&ForceTarget::owner);
    for(std::size_t i=0;i<groups.size();++i) {
      if(source.condition_scope) {
        bool inside=false;
        for(auto id=std::optional{groups[i]};id;id=document.parent_of(*id))
          if(*id==*source.condition_scope){inside=true;break;}
        if(!inside)continue;
      }
      if(std::ranges::find(force.exclusions,groups[i])!=force.exclusions.end())continue;
      if(force.all_bodies){weights[i]=1;continue;}
      auto target=std::ranges::find(force.targets,groups[i],&ForceTarget::owner);
      if(target==force.targets.end())target=all;
      if(target==force.targets.end())continue;
      if(target->application!=ForceApplication::center || target->tag)
        throw std::runtime_error("3D particles require whole-particle Force targets without anchor tags");
      weights[i]=float(target->multiplier);
    }
    if(std::ranges::none_of(weights,[](float weight){return weight!=0;}))continue;
    if(force.kind!=ForceKind::directional && force.kind!=ForceKind::acceleration &&
        force.kind!=ForceKind::wind && force.kind!=ForceKind::drag &&
        force.kind!=ForceKind::attractor && force.kind!=ForceKind::vortex && force.kind!=ForceKind::turbulence)
      throw std::runtime_error("This Force kind is not implemented by 3D GPU particles yet");
    // Use the shared sampled-transform path for animated Force ancestry. Each
    // sample writes the same channels, so the Force keeps one detached copy.
    samples_.clear();changed_.clear();
    for(const auto* track:source.placement_tracks)
      if(const auto value=sample_track(*track,frame)) {
        samples_.push_back({track->id,track->owner,track->property,*value});changed_.push_back(track->owner);
      }
    if(!samples_.empty()) {
      if(!source.placed)source.placed=document;
      apply_animation_samples(*source.placed,samples_,document.mutation_revision(),changed_);
    }
    const auto placement=spatial_world(samples_.empty()?document:*source.placed,force.id).value_or(SpatialMatrix{});
    auto direction=SpatialPoint{force.direction.x,force.direction.y,force.direction_z};
    const auto center=placement.map({});
    if(force.local_direction) {
      const auto end=placement.map(direction);
      direction={end.x-center.x,end.y-center.y,end.z-center.z};
    }
    const auto length=std::hypot(direction.x,direction.y,direction.z);
    const double strength=length>1e-12?force.magnitude*units/length:0;
    Particle3DForce value;
    value.vector={float(direction.x*strength),float(direction.y*strength),float(direction.z*strength),0};
    if(force.kind==ForceKind::wind || force.kind==ForceKind::drag)
      value.vector={float(force.kind==ForceKind::wind?force.velocity.x*units:0),
          float(force.kind==ForceKind::wind?force.velocity.y*units:0),
          float(force.kind==ForceKind::wind?force.velocity_z*units:0),0};
    value.parameters={float(force.kind),float(force.drag_rate),float(force.acceleration_cap*units),1};
    value.center={float(center.x-origin.x),float(center.y-origin.y),float(center.z-origin.z),float(force.range*units)};
    value.radial={float(force.core_radius*units),float(force.magnitude*units),float(force.radial_acceleration*units)};
    if(force.kind==ForceKind::turbulence) {
      normalize_sampled_noise(force.noise);
      const double speed_limit=.25/step_seconds;
      if(std::abs(base.noise.speed)>speed_limit)
        throw std::runtime_error("Noise Speed exceeds one quarter of the 3D particle tick rate");
      force.noise.speed=std::clamp(force.noise.speed,-speed_limit,speed_limit);
      const auto& n=force.noise;
      particle_3d_noise_record(n,frame/document.timeline(board->id).fps,value);
      const auto inv=inverse(placement);
      if(!inv)throw std::runtime_error("Particle Force placement is singular");
      const auto domain=[&](SpatialPoint q) {
        auto local=inv->map(q);
        if(n.mapping==ScalarNoiseMapping::canvas) {
          const auto canvas=transform_point(affine_from(board->transform),{q.x,q.y});
          local.x=canvas.x;local.y=canvas.y;
        }
        return SpatialPoint{local.x/units,-local.y/units,local.z/units};
      };
      const auto o=domain(origin),x=domain({origin.x+1,origin.y,origin.z}),
          y=domain({origin.x,origin.y+1,origin.z}),z=domain({origin.x,origin.y,origin.z+1});
      value.domain_x={float(x.x-o.x),float(y.x-o.x),float(z.x-o.x),float(o.x)};
      value.domain_y={float(x.y-o.y),float(y.y-o.y),float(z.y-o.y),float(o.y)};
      value.domain_z={float(x.z-o.z),float(y.z-o.z),float(z.z-o.z),float(o.z)};
      value.evolution[2]=float(force.turbulence_mode);value.evolution[3]=float(units);
      // Derived curl normalization; base and warp sample a fixed metric domain.
      value.vector[3]=float(ScalarNoiseSettings{}.frequency/force.noise.frequency);
    }
    if(result.forces.size()>=kMaxPhysicsForcesPerWorld)
      throw std::runtime_error("3D GPU particles exceed the 128 Force limit");
    value.group_weights=std::move(weights);
    if(operators)for(const auto& id:source.conditions)
      if(const auto test=operators->condition(id))value.condition=test;
    if(fields && step) {
      const auto program=force.fields.empty()?0U:fields->compile(force.id,kParticle3DForceFieldChannel,origin,frame,*step);
      // Earlier Forces without a stack read zero; a tick with no stacks keeps the list empty.
      if(program || !step->fields.force_programs().empty()) {
        auto& programs=step->fields.edit().force_programs;
        if(programs.size()<result.forces.size())programs.resize(result.forces.size(),0);
        programs.push_back(program);
      }
    }
    result.forces.push_back(std::move(value));
  }
  return result;
}
Particle3DForceTick particle_3d_forces(const Document& document,const Uuid& system,
    SpatialPoint origin,double frame,double step_seconds,const std::vector<Uuid>& groups) {
  return Particle3DForceSampler(document,system).sample(origin,frame,step_seconds,groups);
}
}
