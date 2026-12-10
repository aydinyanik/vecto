#include "box2d_fluid.hpp"
#include "box2d_task_scheduler.hpp"
#include "box2d_walls.hpp"
#include "flip_fluid_internal.hpp"
#include "fluid_foam.hpp"
#include "vecto/core/fluid_grid.hpp"
#include <box2d/box2d.h>
#include <algorithm>
#include <atomic>
#include <exception>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <unordered_set>

namespace vecto::core {
namespace {
using namespace physics::flip;
Point point(b2Vec2 p){return {p.x,p.y};}
[[noreturn]] void fail(const std::string& message){throw std::runtime_error("FLIP: "+message);}
}
Box2dFluid::Box2dFluid(const PhysicsDefinition& definition,PhysicsFluidMaterial material,const std::vector<b2BodyId>& bodies,
                     b2WorldId world,physics::Box2dContactTuning tuning,Box2dTaskScheduler* scheduler)
    :definition_(definition),material_(material),bodies_(bodies),world_(world),contact_tuning_(tuning) {
  if(scheduler&&scheduler->worker_count()>1)settings_.parallel=[scheduler](std::size_t count,
      const std::function<void(std::size_t,std::size_t)>& body) {
    struct Group{const std::function<void(std::size_t,std::size_t)>* body;std::size_t count;unsigned lanes;
                 std::vector<std::exception_ptr> errors;} group{&body,count,
        unsigned(std::min<std::size_t>(scheduler->worker_count(),count)),{}};
    group.errors.resize(group.lanes);
    scheduler->run_tasks(group.lanes,[](unsigned lane,void* context) noexcept {
      auto& g=*static_cast<Group*>(context);
      try{(*g.body)(g.count*lane/g.lanes,g.count*(lane+1)/g.lanes);}
      catch(...){g.errors[lane]=std::current_exception();}
    },&group);
    for(const auto& error:group.errors)if(error)std::rethrow_exception(error);
  };
  const auto& fluid=domain();
  if(fluid.owner.text().empty()||!std::isfinite(fluid.metric_origin.x)||!std::isfinite(fluid.metric_origin.y)||
      length(fluid.metric_origin)>10000)fail("invalid domain identity or metric origin");
  if(definition.world.substeps<1||definition.world.substeps>256)fail("shared substep budget exceeded");
  static_cast<PhysicsFluidSettings&>(settings_)=fluid.settings;settings_.gravity=point(b2World_GetGravity(world));
  settings_.packing=material_==PhysicsFluidMaterial::liquid&&!fluid.particle_systems.empty();
  std::unordered_set<std::uint64_t> ids;
  for(const auto& particle:fluid.seed)if(!ids.insert(particle.id).second)fail("duplicate simulation particle ID");
  auto seed=fluid.seed;clip_seed(seed);
  particles_=std::make_shared<const std::vector<PhysicsFluidParticle>>(std::move(seed));
  inputs(definition.world.start_frame);
  Body none;none.enabled=false;
  if(!particles_->empty()&&!valid_input(settings_,*particles_,none,1./(definition.world.tick_rate*definition.world.substeps)))
    fail("invalid or over-budget initial fluid state");
}
Point Box2dFluid::off_grid(Point p) const {
  const double h=settings_.cell_size,nudge=h*1e-5;
  const auto away=[&](double value){const double offset=value/h-std::round(value/h);return std::abs(offset)<1e-6?value+nudge:value;};
  return {away(p.x),away(p.y)};
}
void Box2dFluid::clip_seed(std::vector<PhysicsFluidParticle>& particles) const {
  for(auto& p:particles)p.position=off_grid(p.position);
  const auto input=capture_boundaries(0);
  std::erase_if(particles,[&](const auto& p){return std::ranges::any_of(input.polygons,[&](const auto& polygon){
    return contains(polygon,p.position,settings_.cell_size*1e-5);});});
}
void Box2dFluid::inputs(double frame) {
  const auto& input=domain();
  auto value=[&](std::size_t index,double base) {
    const auto& track=definition_.fluid_domain_tracks(material_)[index];
    if(track)if(const auto sampled=sample_track(*track,frame))if(const auto* number=std::get_if<double>(&*sampled)) {
      const double units=definition_.world.units_per_meter;
      return index==0||index==5?*number/units:index==1?*number*units*units:index==3?std::tan(*number*std::numbers::pi/180):*number;
    }
    return base;
  };
  const auto& tracks=definition_.fluid_domain_tracks(material_);
  if(tracks[0])fit_fluid_grid(settings_,input.settings.columns*input.settings.cell_size,
      input.settings.rows*input.settings.cell_size,value(0,input.settings.cell_size));
  settings_.density=value(1,input.settings.density);settings_.flip_ratio=value(2,input.settings.flip_ratio);
  settings_.friction=value(3,input.settings.friction);settings_.cohesion=value(4,input.settings.cohesion);
  settings_.foam_speed=value(5,input.settings.foam_speed);settings_.foam_lifetime=value(6,input.settings.foam_lifetime);
  settings_.data_time_smoothing=value(7,input.settings.data_time_smoothing);
  settings_.record_data=input.settings.record_data;
  if(tracks[8])if(const auto sampled=sample_track(*tracks[8],frame))if(const auto* flag=std::get_if<bool>(&*sampled))settings_.record_data=*flag;
  // Artboard left, top, right, bottom to grid left, right, bottom, top (y up).
  const auto walls=physics_walls(definition_,frame);
  settings_.open={!walls[0],!walls[2],!walls[3],!walls[1]};
  if(input.activations.empty())return;
  std::size_t at{};while(at+1<input.activations.size()&&input.activations[at+1].frame<=frame+1e-9)++at;
  if(active_interval_==at)return;
  auto seed=input.activations[at].seed;clip_seed(seed);
  particles_=std::make_shared<const std::vector<PhysicsFluidParticle>>(std::move(seed));active_interval_=at;
  enabled_=input.activations[at].enabled;emitted_.clear();
  granular_={};
}
std::shared_ptr<const PhysicsFluidShards> Box2dFluid::shards() const {
  const auto& input=domain();
  return active_interval_<input.activations.size()?input.activations[active_interval_].shards:nullptr;
}
double Box2dFluid::activation_frame() const {
  const auto& input=domain();
  return active_interval_<input.activations.size()?input.activations[active_interval_].frame:definition_.world.start_frame;
}
std::uint32_t Box2dFluid::substeps(std::uint32_t minimum) const {
  double speed{};for(const auto& p:*particles_)speed=std::max(speed,length(p.velocity));
  const auto input=capture_boundaries(0);
  for(const auto& polygon:input.polygons)for(const auto& vertex:polygon.vertices) {
    const auto& body=input.bodies[vertex.body];
    speed=std::max(speed,length(body.velocity.linear)+std::abs(body.velocity.angular)*length(sub(vertex.position,body.center)));
  }
  speed+=length(point(b2World_GetGravity(world_)))/definition_.world.tick_rate;
  const auto needed=std::ceil(speed/(settings_.cell_size*.35*definition_.world.tick_rate));
  if(!std::isfinite(needed)||needed>256)fail("collider/fluid CFL exceeds the shared 256-substep budget");
  return std::max(minimum,std::uint32_t(needed));
}
Box2dFluid::Solve Box2dFluid::solve(std::stop_token stop,PhysicsFrame& work,double dt,
                       const std::function<void(Boundaries&,double)>& material,bool finest) {
  if(stop.stop_requested())return Solve::cancelled;
  pending_particles_.clear();pending_boundaries_={};applied_.clear();
  if(particles_->empty())return Solve::solved;
  settings_.gravity=point(b2World_GetGravity(world_));
  pending_boundaries_=capture_boundaries(dt);capture_constraints(pending_boundaries_,dt);
  material(pending_boundaries_,dt);
  const bool granular=material_==PhysicsFluidMaterial::granular||settings_.packing;
  if(granular)pending_granular_=granular_;
  auto solved=step_boundaries(settings_,*particles_,pending_boundaries_,dt,stop,granular?&pending_granular_:nullptr);
  if(solved.fluid.cancelled)return Solve::cancelled;
  if(solved.fluid.retry_shorter&&!finest)return Solve::subdivide;
  if(!solved.fluid.diagnostic.empty())fail(solved.fluid.diagnostic);
  // Native integration and material/contact solves still run exactly once in
  // World. Commit only pressure, never the predicted constraint reactions.
  for(std::size_t i=0;i<bodies_.size();++i)if(b2Body_IsEnabled(bodies_[i])&&b2Body_GetType(bodies_[i])==b2_dynamicBody) {
    const auto impulse=solved.impulses[i];
    b2Body_ApplyLinearImpulseToCenter(bodies_[i],{float(impulse.linear.x),float(impulse.linear.y)},true);
    b2Body_ApplyAngularImpulse(bodies_[i],float(impulse.angular),true);
    applied_.emplace_back(i,impulse);
  }
  pending_particles_=std::move(solved.fluid.particles);

  // Domains share each substep; count it once.
  if(material_==PhysicsFluidMaterial::liquid||!definition_.fluid)++work.fluid_substeps;
  work.fluid_pressure_iterations+=solved.fluid.metrics.iterations;
  work.fluid_pressure_residual=std::max(work.fluid_pressure_residual,solved.fluid.metrics.relative_residual);
  // Captured, predicted and actual boundary geometry can coexist while checking
  // the completed native step. Include the nested sparse response work arrays.
  std::size_t bytes=3*pending_boundaries_.bodies.capacity()*sizeof(BoundaryBody);
  for(const auto& p:pending_boundaries_.polygons)bytes+=3*(sizeof(p)+p.vertices.capacity()*sizeof(BoundaryVertex));
  for(const auto& r:pending_boundaries_.rows)bytes+=sizeof(r)+r.terms.capacity()*sizeof(BoundaryTerm);
  bytes+=pending_boundaries_.rows.size()*(64*sizeof(double)+2*sizeof(int));
  bytes+=max_cached_response_dofs*(max_cached_response_dofs*sizeof(double)+sizeof(std::pair<std::size_t,int>));
  scratch_bytes_=std::max(scratch_bytes_,solved.fluid.metrics.scratch_bytes+bytes);
  if(scratch_bytes_>kFluidMaxScratchBytes)fail("shared substep scratch budget exceeded");
  work.fluid_scratch_bytes=std::max<std::uint64_t>(work.fluid_scratch_bytes,scratch_bytes_);
  return Solve::solved;
}
void Box2dFluid::revert() {
  for(const auto& [i,impulse]:applied_) {
    b2Body_ApplyLinearImpulseToCenter(bodies_[i],{float(-impulse.linear.x),float(-impulse.linear.y)},true);
    b2Body_ApplyAngularImpulse(bodies_[i],float(-impulse.angular),true);
  }
  applied_.clear();pending_particles_.clear();
}
void Box2dFluid::finish(PhysicsFrame& work,double dt) {
  applied_.clear();
  if(particles_->empty())return;
  if(material_==PhysicsFluidMaterial::granular||settings_.packing)std::swap(granular_,pending_granular_);
  const auto actual=capture_boundaries(0);
  const auto bounds=swept_boundary_bounds(pending_boundaries_.polygons,actual.polygons);
  const BoundaryIndex index(bounds,settings_.cell_size);
  for(std::size_t i=0;i<actual.bodies.size();++i) {
    const auto& predicted=pending_boundaries_.bodies[i];const auto& body=actual.bodies[i];
    work.fluid_linear_response_error=std::max(work.fluid_linear_response_error,length(sub(body.velocity.linear,predicted.velocity.linear)));
    work.fluid_angular_response_error=std::max(work.fluid_angular_response_error,std::abs(body.velocity.angular-predicted.velocity.angular));
    work.fluid_pose_error=std::max(work.fluid_pose_error,length(sub(body.center,add(predicted.center,mul(predicted.velocity.linear,dt)))));
  }
  std::atomic_bool trapped{};
  for_ranges(settings_,pending_particles_.size(),[&](std::size_t begin,std::size_t end) {
    std::vector<std::uint32_t> near;
    for(std::size_t i=begin;i<end;++i) {
      auto& p=pending_particles_[i];bool corrected{};
      p.position=sweep_boundaries((*particles_)[i].position,p.position,pending_boundaries_.polygons,actual.polygons,
                                  bounds,settings_.cell_size*1e-5,corrected,&index,&settings_);
      const double epsilon=settings_.cell_size*1e-5;
      p.position=clamp_to_tank(settings_,p.position,epsilon);
      if(!inside_tank(settings_,p.position))continue;
      index.query({p.position.x-epsilon,p.position.y-epsilon},{p.position.x+epsilon,p.position.y+epsilon},near);
      for(const std::size_t n:near)
        if(contains(bounds[n],p.position,epsilon)&&contains(actual.polygons[n],p.position,-epsilon*.1))
          trapped=true;
    }
  });
  if(trapped)fail("liquid is trapped between colliders; increase simulation resolution");
  leave_open_sides(pending_particles_);
  advance_foam(settings_,pending_particles_,dt);
  particles_=std::make_shared<const std::vector<PhysicsFluidParticle>>(std::move(pending_particles_));
}
std::vector<PhysicsFluidSolid> Box2dFluid::boundaries(std::vector<std::uint64_t>* bodies) const {
  const auto input=capture_boundaries(0);std::vector<PhysicsFluidSolid> result;
  if(bodies)bodies->clear();
  for(const auto& polygon:input.polygons) {
    PhysicsFluidSolid solid;const auto body=polygon.vertices.front().body;
    if(bodies)bodies->push_back(b2StoreBodyId(bodies_[body]));
    solid.center=input.bodies[body].center;
    const auto q=b2Body_GetRotation(bodies_[body]);solid.angle=std::atan2(double(q.s),double(q.c));
    for(const auto& vertex:polygon.vertices){solid.vertices.push_back(vertex.position);solid.deforming|=vertex.body!=body;}
    result.push_back(std::move(solid));
  }return result;
}
Box2dFluid::Load Box2dFluid::boundary_load() const {
  const auto input=capture_boundaries(0);Load load{input.bodies.size(),0};
  for(const auto& polygon:input.polygons)load.vertices+=polygon.vertices.size();
  return load;
}
std::size_t Box2dFluid::retained_bytes() const {
  std::size_t inputs{};
  for(const auto& interval:domain().activations) {
    inputs+=sizeof(interval)+interval.seed.capacity()*sizeof(PhysicsFluidParticle);
    if(interval.shards)inputs+=interval.shards->bytes();
  }
  for(const auto& track:definition_.fluid_domain_tracks(material_))if(track)inputs+=sizeof(*track)+track->keys.capacity()*sizeof(AnimationKey);
  const std::size_t coupling=(emitted_.size()+written_.size())*48+departed_.size()*(sizeof(PhysicsFluidParticle)+32);
  return sizeof(*this)+2*inputs+scratch_bytes_+coupling+granular_.bytes()+pending_granular_.bytes()+
      (3*particles_->capacity()+2*domain().seed.capacity())*sizeof(PhysicsFluidParticle);
}
} // namespace vecto::core
