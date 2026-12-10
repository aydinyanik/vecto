#pragma once
#include "physics_force_field_sampler.hpp"
#include "vecto/core/physics_force.hpp"
#include "scalar_noise_evaluator.hpp"
#include "turbulence_curl.hpp"
#include <cmath>
#include <stdexcept>

namespace vecto::core {
// Immutable tick-start inputs in the artboard's metric frame, Y down and Z away
// from the viewer. Native particles declare 1 kg with the birth template's
// unit-mass polar inertia (scaled quadratically) about clockwise artboard Z;
// physical particles supply their collision-density mass and solver inertia.
struct ParticleForceQuery final {
  const ParticleIdentity& id;
  SpatialPoint position,velocity,rest_position;
  double mass{},inertia{},units_per_meter{};
  Point origin;
  ParticleDimension dimension{};
  std::uint32_t member{},member_count{1};
};
struct ParticleForceLoad final {
  SpatialPoint force{},impulse{};
  double torque{},angular_impulse{};
};
inline std::uint32_t particle_force_key(const ParticleIdentity& id) {
  // The interned origin carries the FNV-1a prefix over both identity strings.
  std::uint32_t key=id.origin?id.origin->force_prefix:((2166136261u^0xffu)*16777619u^0xffu)*16777619u;
  for(unsigned shift=0;shift<64;shift+=8)key=(key^std::uint8_t(id.ordinal>>shift))*16777619u;
  return key;
}
inline bool particle_force_field_supported(FieldKind kind) {
  return kind==FieldKind::linear||kind==FieldKind::radial||kind==FieldKind::ellipse||kind==FieldKind::rectangle||
      kind==FieldKind::noise||kind==FieldKind::random||kind==FieldKind::index;
}
inline void validate_particle_force(const PhysicsForce& force,const SpatialMatrix& placement,ParticleDimension dimension,bool particle_masks=true) {
  const bool spatial=dimension==ParticleDimension::spatial;
  if(particle_masks)for(const auto& field:force.fields)
    if(field.assignment.kind==FieldLayerKind::source&&!particle_force_field_supported(field.intent.kind))
      throw std::runtime_error("Particle Force Field requires unsupported clock, membership or painted-source inputs");
  if(!spatial) {
    const auto origin=placement.map({}),x=placement.map({1,0,0}),y=placement.map({0,1,0});
    if(std::abs(origin.z)>1e-9||std::abs(x.z)>1e-9||std::abs(y.z)>1e-9||
        ((force.intent.kind==ForceKind::directional||force.intent.kind==ForceKind::acceleration||force.intent.kind==ForceKind::impulse)&&force.intent.direction_z!=0)||
        (force.intent.kind==ForceKind::wind&&force.intent.velocity_z!=0))
      throw std::runtime_error("A planar Force cannot consume out-of-plane placement or XYZ loads");
  }
}
inline ParticleForceLoad sample_particle_force(const PhysicsForce& force,const SpatialMatrix& placement,
    const PhysicsForceFieldSampler& fields,const ParticleForceQuery& query,double multiplier) {
  const auto& intent=force.intent;
  const bool spatial=query.dimension==ParticleDimension::spatial;
  if(!fields)throw std::runtime_error("Particle Force Field program is invalid");
  if(spatial&&!fields.spatial_warning().empty())throw std::runtime_error(std::string(fields.spatial_warning()));
  const Point artboard{query.origin.x+query.position.x*query.units_per_meter,
      query.origin.y+query.position.y*query.units_per_meter};
  const double influence=fields.sample_particle({artboard.x,artboard.y,query.position.z*query.units_per_meter},
      particle_force_key(query.id),query.member,query.member_count,spatial)*multiplier;
  ParticleForceLoad result;if(influence==0)return result;
  const auto scaled=[](SpatialPoint a,double scale){return SpatialPoint{a.x*scale,a.y*scale,a.z*scale};};
  SpatialPoint direction{intent.direction.x,intent.direction.y,spatial?intent.direction_z:0};
  if(intent.local_direction) {
    const auto origin=placement.map({}),point=placement.map(direction);
    direction={point.x-origin.x,point.y-origin.y,spatial?point.z-origin.z:0};
  }
  const double length=std::hypot(direction.x,direction.y,direction.z);
  direction=length>1e-12?scaled(direction,1/length):SpatialPoint{};
  if(intent.kind==ForceKind::impulse) {
    result.impulse=scaled(direction,intent.magnitude*influence);
    result.angular_impulse=intent.angular_impulse*influence;return result;
  }
  if(intent.kind==ForceKind::torque) {result.torque=intent.magnitude*influence;return result;}
  auto load=scaled(direction,intent.magnitude);
  if(intent.kind==ForceKind::wind||intent.kind==ForceKind::drag) {
    const SpatialPoint medium=intent.kind==ForceKind::wind?
        SpatialPoint{intent.velocity.x,intent.velocity.y,spatial?intent.velocity_z:0}:SpatialPoint{};
    load=scaled({medium.x-query.velocity.x,medium.y-query.velocity.y,medium.z-query.velocity.z},intent.drag_rate);
  } else if(intent.kind==ForceKind::attractor||intent.kind==ForceKind::vortex) {
    const auto source=placement.map({});
    const SpatialPoint delta{(artboard.x-source.x)/query.units_per_meter,
        (artboard.y-source.y)/query.units_per_meter,spatial?query.position.z-source.z/query.units_per_meter:0};
    const double radius=std::hypot(delta.x,delta.y,delta.z);
    if(radius==0||radius>=intent.range)return result;
    const double t=radius/intent.range,weight=(1-t)*(1-t)*(1+2*t)/std::hypot(radius,intent.core_radius);
    const double radial=intent.kind==ForceKind::attractor?intent.magnitude:intent.radial_acceleration;
    const double spin=intent.kind==ForceKind::vortex?intent.magnitude:0;
    // Vortex and angular response have an explicit artboard-Z axis. Radial
    // attraction is spherical in XYZ; positive spin is clockwise in document XY.
    load={(-delta.x*radial-delta.y*spin)*weight,(-delta.y*radial+delta.x*spin)*weight,-delta.z*radial*weight};
  } else if(intent.kind==ForceKind::turbulence) {
    const auto inv=inverse(placement);if(!inv)throw std::runtime_error("Particle Force placement is singular");
    auto local=inv->map({artboard.x,artboard.y,query.position.z*query.units_per_meter});
    if(intent.noise.mapping==ScalarNoiseMapping::canvas) {
      const auto canvas=transform_point(force.canvas_transform,artboard);local={canvas.x,canvas.y,local.z};
    }
    const SpatialPoint p{local.x/query.units_per_meter,-local.y/query.units_per_meter,local.z/query.units_per_meter};
    constexpr double scale=1;
    const auto noise=[&](Point point){
      const auto value=sample_scalar_noise(intent.noise,{scale,scale},point);
      if(!value)throw std::runtime_error("Particle turbulence sampling failed");
      return *value;
    };
    if(intent.turbulence_mode==TurbulenceMode::curl) {
      const auto origin=inv->map({});
      std::array<SpatialPoint,3> axes;
      for(unsigned i=0;i<3;++i) {
        const SpatialPoint axis{i==0?1.:0.,i==1?1.:0.,i==2?1.:0.};
        const auto mapped=inv->map(axis);
        axes[i]={mapped.x-origin.x,-(mapped.y-origin.y),mapped.z-origin.z};
        if(intent.noise.mapping==ScalarNoiseMapping::canvas) {
          const auto a=transform_point(force.canvas_transform,{axis.x,axis.y});
          const auto b=transform_point(force.canvas_transform,{});
          axes[i].x=a.x-b.x;axes[i].y=-(a.y-b.y);
        }
      }
      const auto curl=sample_turbulence_curl(intent.noise,p,axes,spatial);
      if(!curl)throw std::runtime_error("Particle curl turbulence sampling failed");
      load=scaled(*curl,intent.magnitude);
    } else if(spatial) {
      const auto volume=[&](std::array<double,3> q) {
        const auto value=sample_scalar_noise_volume(intent.noise,q,true);
        if(!value)throw std::runtime_error("Spatial particle turbulence sampling failed");
        return *value;
      };
      load={volume({p.x,p.y,p.z}),volume({p.x+19.193,p.y-73.731,p.z+31.17}),
          volume({p.x-47.113,p.y+11.317,p.z-19.193})};
      load=scaled(load,intent.magnitude);
    } else load={noise({p.x,p.y})*intent.magnitude,noise({p.x+19.193*scale,p.y-73.731*scale})*intent.magnitude,0};
  }
  if(intent.kind==ForceKind::wind||intent.kind==ForceKind::drag||intent.kind==ForceKind::attractor||intent.kind==ForceKind::vortex) {
    const double magnitude=std::hypot(load.x,load.y,load.z);
    if(magnitude>intent.acceleration_cap&&magnitude>0)load=scaled(load,intent.acceleration_cap/magnitude);
  }
  result.force=scaled(load,influence*(intent.kind==ForceKind::directional?1:query.mass));
  return result;
}
} // namespace vecto::core
