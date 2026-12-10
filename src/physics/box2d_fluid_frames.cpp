#include "box2d_fluid_frames.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace vecto::core {
std::size_t fluid_tick_bytes(const FluidTick& tick) {
  std::size_t bytes=tick.solids.capacity()*sizeof(PhysicsFluidSolid)+tick.solid_bodies.capacity()*sizeof(std::uint64_t);
  for(const auto& solid:tick.solids)bytes+=solid.vertices.capacity()*sizeof(Point);
  for(const auto& domain:tick.domains)if(domain)bytes+=sizeof(*domain)+domain->motion.capacity()*sizeof(FluidMotion)+
      domain->display.capacity()*sizeof(FluidDisplayState);
  return bytes;
}
FluidSnapshot capture_fluid_snapshot(const std::vector<PhysicsFluidParticle>& particles,
    std::shared_ptr<const std::vector<FluidIdentity>>& identity,bool display) {
  // Different identity pointers mark a discrete fill boundary: never interpolate across it.
  const bool same=identity&&identity->size()==particles.size()&&
      std::ranges::equal(*identity,particles,[](const auto& k,const auto& p){return k.id==p.id&&k.area==p.area;});
  if(!same) {
    auto fresh=std::make_shared<std::vector<FluidIdentity>>();fresh->reserve(particles.size());
    for(const auto& p:particles)fresh->push_back({p.id,p.area});
    identity=std::move(fresh);
  }
  FluidSnapshot snapshot{identity,{},{},{},0};snapshot.motion.reserve(particles.size());
  for(const auto& p:particles)snapshot.motion.push_back({float(p.position.x),float(p.position.y),
      float(p.velocity.x),float(p.velocity.y),float(p.angle)});
  if(display) {
    snapshot.display.reserve(particles.size());
    for(const auto& p:particles)snapshot.display.push_back({float(p.age),float(p.foam),
        float(p.display_velocity.x),float(p.display_velocity.y)});
  }
  return snapshot;
}
PhysicsFluidFrame interpolate_fluid(const PhysicsDefinition& definition,PhysicsFluidMaterial material,
    const FluidTick& a,std::int64_t first,const FluidTick& b,std::int64_t last,double blend,double frame) {
  const auto index=std::size_t(material);
  const auto& domain=*definition.fluid_domain(material);
  if(!a.domains[index]||!b.domains[index])throw std::runtime_error("Incomplete shared fluid tick pair");
  const auto& x=*a.domains[index];const auto& y=*b.domains[index];
  PhysicsFluidFrame result;
  result.owner=domain.owner;result.artboard=definition.world.artboard;result.material=material;
  result.metric_origin=domain.metric_origin;
  result.first_tick=first;result.last_tick=last;result.blend=blend;
  result.shards=x.shards;result.age=std::max(0.,(frame-x.activation_frame)/definition.fps);
  if(a.solid_bodies!=b.solid_bodies)result.solids=blend>0?b.solids:a.solids;
  else for(std::size_t i=0;i<a.solids.size();++i) {
    auto solid=a.solids[i];const auto& end=b.solids[i];
    if(solid.vertices.size()!=end.vertices.size())throw std::runtime_error("Fluid boundary vertex topology changed");
    const auto center=solid.center;const double rotation=blend*std::remainder(end.angle-solid.angle,2*std::numbers::pi);
    solid.center={solid.center.x+blend*(end.center.x-solid.center.x),solid.center.y+blend*(end.center.y-solid.center.y)};
    solid.angle+=rotation;
    for(std::size_t k=0;k<solid.vertices.size();++k) {
      auto& p=solid.vertices[k];
      if(solid.deforming)p={p.x+blend*(end.vertices[k].x-p.x),p.y+blend*(end.vertices[k].y-p.y)};
      else {const double dx=p.x-center.x,dy=p.y-center.y;
        p={solid.center.x+std::cos(rotation)*dx-std::sin(rotation)*dy,solid.center.y+std::sin(rotation)*dx+std::cos(rotation)*dy};}
    }
    result.solids.push_back(std::move(solid));
  }
  // Activation, births and deaths are discrete boundaries: never interpolate different fills.
  const auto count=x.motion.size();
  result.particles.reserve(count);
  if(x.identity!=y.identity) {
    for(std::size_t i=0;i<count;++i)result.particles.push_back(x.particle(i));
    return result;
  }
  for(std::size_t i=0;i<count;++i) {
    const auto p0=x.particle(i),p1=y.particle(i);
    auto p=p0;
    p.position={p0.position.x+blend*(p1.position.x-p0.position.x),p0.position.y+blend*(p1.position.y-p0.position.y)};
    p.velocity={p0.velocity.x+blend*(p1.velocity.x-p0.velocity.x),p0.velocity.y+blend*(p1.velocity.y-p0.velocity.y)};
    p.angle=p0.angle+blend*(p1.angle-p0.angle);
    if(x.display.empty()||y.display.empty()){result.particles.push_back(p);continue;}
    p.age=p0.age+blend*(p1.age-p0.age);p.foam=p0.foam+blend*(p1.foam-p0.foam);
    p.display_velocity={p0.display_velocity.x+blend*(p1.display_velocity.x-p0.display_velocity.x),
        p0.display_velocity.y+blend*(p1.display_velocity.y-p0.display_velocity.y)};
    result.particles.push_back(p);
  }
  return result;
}
} // namespace vecto::core
