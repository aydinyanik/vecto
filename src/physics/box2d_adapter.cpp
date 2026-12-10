#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/physics_force_animation.hpp"
#include <box2d/box2d.h>
#include "box2d_task_scheduler.hpp"
#include "box2d_fluid.hpp"
#include "box2d_fluid_frames.hpp"
#include "box2d_walls.hpp"
#include "physics_fracture.hpp"
#include "flip_fluid_internal.hpp"
#include "../evaluation/scalar_noise_evaluator.hpp"
#include "../evaluation/turbulence_curl.hpp"
#include "../evaluation/physics_force_field_sampler.hpp"
#include "../evaluation/physics_spatial_sampling.hpp"
#include "../evaluation/particle_force_sampler.hpp"
#include "../evaluation/particle_geometry.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "physics_field_layers.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <unordered_map>
#include <chrono>
#include <numbers>
#include <limits>
#include <stdexcept>
#include <thread>
#include <map>
#include <set>
#include <string_view>
#include <tuple>

namespace vecto::core {
namespace {
constexpr double pi = std::numbers::pi;
// b2Rot_GetAngle uses a polynomial atan2 approximation whose per-tick error
// makes a constant spin non-linear between ticks; read the solver angle exactly.
double exact_angle(b2Rot rotation) { return std::atan2(double(rotation.s), double(rotation.c)); }
struct RigidPose { Point position; double angle{}, mass{}; bool awake{}, discontinuity{}; Point velocity; double angular_velocity{}; };
struct Tick {
  std::int64_t number{};
  std::vector<RigidPose> poses;
  std::vector<PhysicsMotorState> motors;
  std::vector<PhysicsConstraintState> constraints;
  FluidTick fluid;
  std::vector<ParticleFrame> particles;
  std::vector<ParticleFrame> particle_ends; // solved endpoint before boundary retire/birth operations
  FractureTick fracture;
  std::string warning;
};
std::size_t tick_bytes(const Tick& tick) {
  std::size_t solid_bytes=fluid_tick_bytes(tick.fluid)+tick.warning.capacity();
  for(const auto& frame:tick.particles)solid_bytes+=frame.retained_bytes;
  for(const auto& frame:tick.particle_ends)solid_bytes+=frame.retained_bytes;
  return solid_bytes+sizeof(Tick)+tick.poses.capacity()*sizeof(RigidPose)+tick.motors.capacity()*sizeof(PhysicsMotorState)+
      tick.constraints.capacity()*sizeof(PhysicsConstraintState)+tick.fracture.poses.capacity()*sizeof(FragmentPose);
}
// Whether a whole frame reads this tick, using the seek's own frame-to-tick mapping.
bool sampled_by_frame(std::int64_t tick, const PhysicsDefinition& definition) {
  const double rate=definition.world.tick_rate/definition.fps;
  if(!(rate>0.0)||!std::isfinite(rate)||rate<0.05) return true;
  const double start=definition.world.start_frame;
  const auto lowest=static_cast<std::int64_t>(std::floor((tick-1)/rate+start))-1;
  for(auto frame=lowest; frame<=lowest+static_cast<std::int64_t>(std::ceil(2.0/rate))+3; ++frame) {
    const double time=std::max(0.0,double(frame)-start)*rate;
    const auto first=static_cast<std::int64_t>(std::floor(time));
    if(first==tick||(time-double(first)>1e-9&&first+1==tick)) return true;
  }
  return false;
}
// Evicts ticks no whole frame reads before the oldest needed one, so scrubbing
// back keeps hitting retained frames. The newest two ticks are never chosen.
std::deque<Tick>::iterator evictable_tick(std::deque<Tick>& ticks, const PhysicsDefinition& definition) {
  for(auto at=ticks.begin(); at+2<ticks.end(); ++at)
    if(!sampled_by_frame(at->number,definition)) return at;
  return ticks.begin();
}
#include "physics_particle_frames.inc"
b2Polygon polygon_shape(const std::vector<Point>& points, double units) {
  if(points.size()<3 || points.size()>8) throw std::runtime_error("Collision polygon requires 3 to 8 vertices");
  b2Vec2 vertices[8];
  double signed_area{};
  for(std::size_t i=0;i<points.size();++i) {
    const auto a=points[i],b=points[(i+1)%points.size()],c=points[(i+2)%points.size()];
    if(!std::isfinite(a.x)||!std::isfinite(a.y)||std::hypot(a.x,a.y)/units>1000)
      throw std::runtime_error("Invalid collision polygon coordinates");
    if((b.x-a.x)*(c.y-b.y)-(b.y-a.y)*(c.x-b.x)<=0)
      throw std::runtime_error("Collision polygon must be strictly convex with positive winding");
    signed_area+=a.x*b.y-a.y*b.x;
    vertices[i]={float(a.x/units),float(-a.y/units)};
  }
  // The geometry layer already produced a strictly convex ordered region. Avoid
  // b2ComputeHull's aggressive welding, which can change the authored tolerance.
  b2Hull hull{};hull.count=int(points.size());
  for(int i=0;i<hull.count;++i) hull.points[i]=vertices[hull.count-1-i];
  if(!b2ValidateHull(&hull))
    throw std::runtime_error("Collision feature is too thin in metric space; increase tolerance or adjust units");
  auto polygon=b2MakePolygon(&hull,0);
  if(signed_area<=0) throw std::runtime_error("Collision polygon has no area");
  return polygon;
}
#include "physics_motion.inc"
struct World {
  PhysicsDefinition definition;
  mutable Box2dTaskScheduler* scheduler{}; // acquired lazily, also by const particle passes
  std::function<Box2dTaskScheduler*()> acquire_scheduler;
  b2WorldId id{b2_nullWorldId};
  std::vector<b2BodyId> bodies;
  std::vector<double> angles, previous_angles;
  std::vector<bool> jumps;
  std::deque<Tick> ticks;  // ascending tick numbers; change only through the helpers below
  std::size_t tick_storage{};  // tick_bytes of all ticks, kept in step with every change
  // Liquid and granular domains, stepped in material order inside each shared substep.
  std::vector<std::unique_ptr<Box2dFluid>> fluids;
  // Fluid and Soft Body solver bodies: compiled bodies, then live Breakable fragments.
  std::vector<b2BodyId> colliders;
  std::unordered_map<std::uint64_t,std::size_t> fragment_colliders; // b2StoreBodyId -> colliders index
  bool colliders_changed{};
  void refresh_colliders() {
    colliders.assign(bodies.begin(),bodies.end());fracture.append_bodies(colliders);
    fragment_colliders.clear();
    for(auto i=bodies.size();i<colliders.size();++i)fragment_colliders.emplace(b2StoreBodyId(colliders[i]),i);
    colliders_changed=true;
  }
  std::array<std::shared_ptr<const std::vector<FluidIdentity>>,2> fluid_identity; // latest retained fill identity
  std::int64_t tick{};
  std::size_t retained_memory{},session_budget{kPhysicsSessionBudgetBytes-16*1024*1024};
  std::vector<ParticleFrame> particle_ends;
  std::string particle_force_warning;
  FractureSystem fracture;
  Box2dWalls walls;
  ~World() { if (b2World_IsValid(id)) b2DestroyWorld(id); }
  void push_tick(Tick sample) { tick_storage+=tick_bytes(sample); ticks.push_back(std::move(sample)); }
  void erase_tick(std::deque<Tick>::iterator at) {
    tick_storage-=tick_bytes(*at); recycle_particle_frames(*at); ticks.erase(at);
  }
  void recount_ticks() { tick_storage=0; for(const auto& sample:ticks) tick_storage+=tick_bytes(sample); }
  [[nodiscard]] const Tick* find_tick(std::int64_t number) const {
    const auto found=std::ranges::lower_bound(ticks,number,{},&Tick::number);
    return found!=ticks.end()&&found->number==number?&*found:nullptr;
  }
#include "physics_forces.inc"
#include "physics_connections.inc"
#include "physics_motors.inc"
#include "physics_guides.inc"
#include "physics_rope_material.inc"
#include "physics_hinges.inc"
#include "physics_soft_boundary.inc"
#include "physics_soft_contacts.inc"
#include "physics_soft_springs.inc"
#include "physics_soft_bodies.inc"
#include "physics_loom_pins.inc"
  PhysicsConstraintMotionSampler constraint_motion_sampler;
  std::vector<MotionTarget> constraint_targets;
  // Constraint-followed Kinematic poses at `frame`; Dynamic targets hold this step's start.
  std::vector<std::optional<AffineTransform>> sample_constraint_motion(double frame,std::stop_token stop) {
    if(!constraint_motion_sampler)constraint_motion_sampler=definition.constraint_motion_input.make_sampler();
    const double units=definition.world.units_per_meter;
    std::vector<std::optional<AffineTransform>> dynamic(bodies.size());
    for(std::size_t i=0;i<bodies.size();++i)if(definition.bodies[i].intent.mode==RigidBodyMode::dynamic) {
      const auto& o=definition.bodies[i].initial;const auto p=b2Body_GetPosition(bodies[i]);
      const double c=std::cos(-angles[i]),s=std::sin(-angles[i]);
      dynamic[i]=AffineTransform{c*o.a-s*o.b,s*o.a+c*o.b,c*o.c-s*o.d,s*o.c+c*o.d,
          definition.world.origin.x+p.x*units,definition.world.origin.y-p.y*units};
    }
    auto sampled=constraint_motion_sampler(frame,definition.bodies,dynamic,stop);
    if(!stop.stop_requested()&&sampled.size()!=bodies.size())throw std::runtime_error("Incomplete constrained Kinematic sample");
    return sampled;
  }
  bool constraint_motion_inputs(double first,double last,std::stop_token stop) {
    if(!definition.constraint_motion_input.make_sampler)return true;
    std::vector<bool> jumped(bodies.size(),false);
    const auto& steps=definition.constraint_motion_input.step_frames;
    auto begin=std::upper_bound(steps.begin(),steps.end(),first),end=std::upper_bound(begin,steps.end(),last);
    if(end-begin>16)throw std::runtime_error("Constrained Kinematic bodies exceed 16 Step boundaries in one physics tick");
    // Target switches and stepped tag values teleport only bodies they actually move.
    for(auto it=begin;it!=end;++it) {
      const auto before=sample_constraint_motion(std::nextafter(*it,-std::numeric_limits<double>::infinity()),stop);
      const auto after=sample_constraint_motion(*it,stop);
      if(stop.stop_requested())return false;
      for(std::size_t i=0;i<bodies.size();++i)if(before[i]&&after[i]&&
          (std::abs(before[i]->tx-after[i]->tx)+std::abs(before[i]->ty-after[i]->ty)>1e-6||
           std::abs(before[i]->a-after[i]->a)+std::abs(before[i]->b-after[i]->b)>1e-9))jumped[i]=true;
    }
    const auto sampled=sample_constraint_motion(last,stop);
    if(stop.stop_requested())return false;
    constraint_targets.assign(bodies.size(),{});
    for(std::size_t i=0;i<bodies.size();++i)if(definition.bodies[i].constraint_motion) {
      if(!sampled[i])throw std::runtime_error("Constrained Kinematic body has no world transform");
      // Position and rotation only; the angle is relative to the initial pose and kept
      // continuous with the body's current (unwrapped) angle.
      const auto& m=*sampled[i];const auto& o=definition.bodies[i].initial;
      double angle=std::atan2(m.b,m.a)-std::atan2(o.b,o.a);
      angle+=2*pi*std::round((-angles[i]-angle)/(2*pi));
      constraint_targets[i]={{m.tx,m.ty},angle,jumped[i]};
    }
    return true;
  }
#include "physics_particles.inc"
#include "physics_particle_appearance.inc"
#include "physics_particle_forces.inc"
  void ensure_solver() {
    if(b2World_IsValid(id))return;
    if(!scheduler&&acquire_scheduler)scheduler=acquire_scheduler();
    auto config = b2DefaultWorldDef();
    config.gravity = {float(definition.world.gravity_x), float(-definition.world.gravity_y)};
    if(definition.has_fluid_domain())config.enableSleep=false;
    if (scheduler) scheduler->configure(config);
    id = b2CreateWorld(&config);
    b2World_SetCustomFilterCallback(id,[](b2ShapeId a,b2ShapeId b,void*) {
      // Definitions are immutable for this world's lifetime. No allocation or
      // mutable state in Box2D callbacks; adjacency changes require a safe rebuild.
      const auto* x=static_cast<const CollisionBody*>(b2Shape_GetUserData(a));
      const auto* y=static_cast<const CollisionBody*>(b2Shape_GetUserData(b));
      if(x&&y&&x->particle_system&&y->particle_system&&(!x->particle_collisions||!y->particle_collisions))return false;
      if(x&&y&&x->soft_body&&x->soft_body==y->soft_body)return false;
      if(!x||!y||!x->rope||x->rope!=y->rope)return true;
      const auto gap=x->occurrence>y->occurrence?x->occurrence-y->occurrence:y->occurrence-x->occurrence;
      const double material_gap=std::max(x->rope_material_begin,y->rope_material_begin)-
          std::min(x->rope_material_end,y->rope_material_end);
      // Very short capsules also overlap the next material neighbors at rest.
      // Exclude only a diameter-sized local material neighborhood, independent
      // of sample count. Distant folded material still collides normally.
      return x->rope_self_collision&&y->rope_self_collision&&gap>1&&material_gap>=x->radius+y->radius;
    },nullptr);
    walls.create(id,definition);
  }
  void initialize(std::stop_token stop) {
    fluids.clear();
    if (b2World_IsValid(id)) b2DestroyWorld(id);
    id=b2_nullWorldId;walls={};
    particle_systems.clear();ticks.clear();tick_storage=0;particle_ends.clear();particle_force_warning.clear();
    rope_materials.clear();rope_wave_speeds.clear();rope_substeps=definition.world.substeps;
    loom_pin_sampler={};loom_pin_positions.clear();loom_pin_jumps.clear();loom_pin_geometry_bytes=0;
    constraint_motion_sampler={};constraint_targets.clear();
    // The native particle lane shares only clock metadata. Allocate Box2D lazily
    // for ordinary solver objects or the first enabled physical particle birth.
    if(!definition.bodies.empty()||!definition.hinges.empty()||definition.has_fluid_domain())ensure_solver();
    force_inputs=definition.forces;
    if(definition.force_graph_input.identities.size()>kMaxPhysicsForcesPerWorld)
      throw std::runtime_error("Graph Force world exceeds the Force identity budget");
    graph_force_sampler=definition.force_graph_input.make_sampler?definition.force_graph_input.make_sampler():PhysicsForceSampler{};
    if(definition.force_graph_input.make_sampler&&!graph_force_sampler)
      throw std::runtime_error("Graph Force definition returned an empty sampler");
    graph_force_bytes=0;graph_force_warning.clear();
    if(graph_force_sampler) {
      force_inputs.clear();force_inputs.resize(definition.force_graph_input.identities.size());
      for(std::size_t i=0;i<force_inputs.size();++i) {
        force_inputs[i].intent.id=definition.force_graph_input.identities[i];force_inputs[i].intent.enabled=false;
      }
    }
    impulse_fired.assign(force_inputs.size(),false);
    force_active.assign(force_inputs.size(),false);
    pending_impulses.clear();pending_impulses.reserve(force_inputs.size());
    drives.clear();
    connections.clear();pending_breaks.clear();pending_breaks.reserve(definition.hinges.size());
    drive_strengths.assign(definition.hinges.size(),1);
    bodies.clear(); angles.clear(); previous_angles.clear(); jumps.assign(definition.bodies.size(), false); tick = 0;
    const double units = definition.world.units_per_meter;
    const Point origin = definition.world.origin;
    for (const auto& body : definition.bodies) {
      auto settings = b2DefaultBodyDef();
      settings.type = body.intent.mode == RigidBodyMode::kinematic ? b2_kinematicBody :
          body.intent.mode == RigidBodyMode::dynamic ? b2_dynamicBody : b2_staticBody;
      settings.position = {float((body.initial.tx - origin.x) / units),
                           float(-(body.initial.ty - origin.y) / units)};
      settings.linearVelocity = {float(body.intent.velocity_x), float(-body.intent.velocity_y)};
      settings.angularVelocity = float(-body.intent.angular_velocity * pi / 180);
      settings.linearDamping = float(body.intent.linear_damping);
      settings.angularDamping = float(body.intent.angular_damping);
      settings.gravityScale = float(body.intent.gravity_scale);
      settings.fixedRotation = body.intent.fixed_rotation;
      settings.enableSleep = body.intent.allow_sleep;
      settings.isBullet = body.intent.bullet;
      const auto handle = b2CreateBody(id, &settings);
      bodies.push_back(handle); angles.push_back(0); previous_angles.push_back(0);
      auto shape = b2DefaultShapeDef();
      shape.density = float(body.intent.density);
      shape.material.friction = float(body.intent.friction);
      shape.material.restitution = float(body.intent.restitution);
      shape.filter.categoryBits=std::uint64_t(body.intent.collision_category);
      shape.filter.maskBits=std::uint64_t(body.intent.collision_mask);
      shape.userData=const_cast<CollisionBody*>(&body);
      shape.enableHitEvents=FractureSystem::breakable(body);
      if(body.soft_body||body.loom_pin) {
        // Soft boundaries are created later; Loom supports have no fixtures.
      } else if(body.capsule) {
        const auto a=(*body.capsule)[0],b=(*body.capsule)[1];
        const b2Capsule capsule{{float(a.x/units),float(-a.y/units)},{float(b.x/units),float(-b.y/units)},float(body.radius/units)};
        b2CreateCapsuleShape(handle,&shape,&capsule);
      } else if (body.radius > 0) {
        const b2Circle circle{{0, 0}, float(body.radius / units)};
        b2CreateCircleShape(handle, &shape, &circle);
      } else if (!body.pieces.empty()) {
        for(const auto& piece:body.pieces) {
          const auto polygon=polygon_shape(piece,units);
          b2CreatePolygonShape(handle,&shape,&polygon);
        }
      } else if(!body.soft_body) {
        b2Vec2 vertices[4];
        for (std::size_t i = 0; i < 4; ++i)
          vertices[i] = {float(body.corners[i].x / units), float(-body.corners[i].y / units)};
        const auto hull = b2ComputeHull(vertices, 4);
        if (hull.count != 4 || !b2ValidateHull(&hull))
          throw std::runtime_error("Collision rectangle is too small or degenerate in metric space");
        const auto polygon = b2MakePolygon(&hull, 0);
        b2CreatePolygonShape(handle, &shape, &polygon);
      }
      if(body.soft_body) {
        if(!std::isfinite(body.particle_mass)||body.particle_mass<=0)throw std::runtime_error("Invalid Soft Body particle mass");
        b2MassData mass{};mass.mass=float(body.particle_mass);b2Body_SetMassData(handle,mass);
      }
    }
    create_hinges();
    create_soft_bodies();
    colliders=bodies;fragment_colliders.clear();colliders_changed=true;
    FractureColliderBudget fragment_budget;
    for(const auto material:{PhysicsFluidMaterial::liquid,PhysicsFluidMaterial::granular})if(definition.fluid_domain(material)) {
      const auto config=b2DefaultWorldDef();
      fluids.push_back(std::make_unique<Box2dFluid>(definition,material,colliders,id,
          physics::Box2dContactTuning{config.contactHertz,config.contactDampingRatio,config.maxContactPushSpeed},scheduler));
      // Fragments share the boundary budget; the margin covers walls and statics that
      // join only through contacts and constraints.
      const auto load=fluids.back()->boundary_load();
      constexpr std::size_t margin=64;
      fragment_budget.bodies=physics::flip::max_boundary_bodies-std::min(physics::flip::max_boundary_bodies,load.bodies+margin);
      fragment_budget.vertices=physics::flip::max_boundary_vertices-std::min(physics::flip::max_boundary_vertices,load.vertices+margin*8);
    }
    for(const auto& source:definition.particles) {
      if(!source.make_sampler)throw std::runtime_error("Particle system has no immutable tick sampler");
      ParticleSystemState state;state.owner=source.owner;state.sampler=source.make_sampler();
      state.impulse_fired.assign(force_inputs.size(),false);
      if(!state.sampler)throw std::runtime_error("Particle system returned an empty tick sampler");
      particle_systems.push_back(std::move(state));
    }
    std::ranges::sort(particle_systems,{},[](const auto& system){return system.owner.text();});
    prepare_particles(stop);
    fracture.reset(definition,bodies,angles,id,fragment_budget);
  }
  double inputs(std::stop_token stop) {
    const auto begin = std::chrono::steady_clock::now();
    const double first = definition.world.start_frame + double(tick) * definition.fps / definition.world.tick_rate;
    const double last = definition.world.start_frame + double(tick + 1) * definition.fps / definition.world.tick_rate;
    if(!b2World_IsValid(id)) {
      apply_forces(first,stop);
      return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
    }
    if(!loom_pin_inputs(first,last,stop)||!constraint_motion_inputs(first,last,stop))
      return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
    const auto gx = physics_number(definition.gravity_x_track, first, definition.world.gravity_x, 100);
    const auto gy = physics_number(definition.gravity_y_track, first, definition.world.gravity_y, 100);
    const auto old = b2World_GetGravity(id);
    const bool gravity_changed = old.x != float(gx) || old.y != float(-gy);
    b2World_SetGravity(id, {float(gx), float(-gy)});
    walls.update(definition, first);
    for(const auto& system:particle_systems) {
      const float scale=system.input.settings.use_document_gravity?1.f:0.f;
      for(const auto& entry:system.bodies) {
        const auto handle=entry.second.handle;
        if((gravity_changed&&scale!=0)||b2Body_GetGravityScale(handle)!=scale)b2Body_SetAwake(handle,true);
        b2Body_SetGravityScale(handle,scale);
      }
    }
    const double units = definition.world.units_per_meter;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
      const auto& source = definition.bodies[i]; const auto handle = bodies[i]; jumps[i] = false;
      if (source.intent.mode == RigidBodyMode::dynamic) {
        const float scale = float(physics_number(source.gravity_track, first, source.intent.gravity_scale, 10));
        if (gravity_changed || b2Body_GetGravityScale(handle) != scale) b2Body_SetAwake(handle, true);
        b2Body_SetGravityScale(handle, scale);
      } else if (source.intent.mode == RigidBodyMode::kinematic && !fracture.broken(i) &&
                 (!source.motion.empty()||source.loom_pin||source.constraint_motion)) {
        const auto target = source.loom_pin?MotionTarget{loom_pin_positions[i],0,loom_pin_jumps[i]}:
            source.constraint_motion?constraint_targets[i]:motion_target(source, definition.world.start_frame, first, last);
        const b2Vec2 position{float((target.position.x-definition.world.origin.x)/units),
                              float(-(target.position.y-definition.world.origin.y)/units)};
        const double angle = -target.angle;
        if (target.jump) {
          b2Body_SetTransform(handle, position, b2MakeRot(float(angle)));
          b2Body_SetLinearVelocity(handle, {0,0}); b2Body_SetAngularVelocity(handle, 0);
          angles[i] = angle; previous_angles[i] = exact_angle(b2Body_GetRotation(handle));
          jumps[i] = true;
        } else {
          const auto current = b2Body_GetPosition(handle);
          const double rate = definition.world.tick_rate;
          const b2Vec2 velocity{float((position.x-current.x)*rate),float((position.y-current.y)*rate)};
          const double angular_velocity = (angle-angles[i])*rate;
          if (std::hypot(velocity.x,velocity.y) > 400 || std::abs(angular_velocity)/rate > pi*.5)
            throw std::runtime_error("Kinematic motion exceeds supported velocity; slow the keys or increase tick rate");
          b2Body_SetLinearVelocity(handle, velocity);
          b2Body_SetAngularVelocity(handle, float(angular_velocity));
        }
      }
    }
    apply_forces(first,stop);
    connection_inputs(first);
    motor_inputs(first);
    rope_material_inputs(first);
    soft_inputs(first);
    fracture.begin_tick(first,tick);
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
  }
  Tick capture() {
    Tick result; result.number = tick; result.poses.reserve(bodies.size());result.warning=particle_force_warning;
    if(!fracture.warning().empty())result.warning+=(result.warning.empty()?"":"\n")+fracture.warning();
    for (std::size_t i = 0; i < bodies.size(); ++i) {
      const auto position = b2Body_GetPosition(bodies[i]);
      if(!std::isfinite(position.x)||!std::isfinite(position.y)||std::hypot(position.x,position.y)>10000)
        throw std::runtime_error("Simulation exceeded metric world extents; reduce loads or adjust solver settings");
      const double angle = exact_angle(b2Body_GetRotation(bodies[i]));
      angles[i] += std::remainder(angle - previous_angles[i], 2 * pi);
      previous_angles[i] = angle;
      // The body origin's velocity (the linear velocity is the center of mass's).
      const auto velocity = b2Body_GetWorldPointVelocity(bodies[i], position);
      result.poses.push_back({{position.x, position.y}, angles[i],
                             b2Body_GetMass(bodies[i]), b2Body_IsAwake(bodies[i]), jumps[i],
                             {velocity.x, velocity.y}, b2Body_GetAngularVelocity(bodies[i])});
    }
    result.motors=capture_motors();
    result.constraints=capture_connections();
    for(const auto& fluid:fluids) {
      fluid->prune(fluid_populations(*fluid));
      const auto index=std::size_t(fluid->material());
      auto snapshot=capture_fluid_snapshot(*fluid->capture(),fluid_identity[index],fluid->records_data());
      snapshot.shards=fluid->shards();snapshot.activation_frame=fluid->activation_frame();
      result.fluid.domains[index]=std::move(snapshot);
    }
    if(!fluids.empty())result.fluid.solids=fluids.front()->boundaries(&result.fluid.solid_bodies);
    result.particles=capture_particles();
    result.particle_ends=std::move(particle_ends);
    result.fracture=fracture.capture();
    return result;
  }
};
}
struct PhysicsSimulation::Impl {
  std::unique_ptr<Box2dTaskScheduler> scheduler;
  std::deque<std::unique_ptr<World>> worlds;
};
PhysicsSimulation::PhysicsSimulation() : impl_(std::make_unique<Impl>()) {}
PhysicsSimulation::~PhysicsSimulation() = default;
void PhysicsSimulation::reset() { impl_->worlds.clear(); }
PhysicsFrame PhysicsSimulation::sample(const PhysicsDefinition& definition, double frame,
                                       std::stop_token stop, std::stop_token seek,std::size_t retained_budget) try {
  PhysicsFrame result;
  result.frame=frame;
  retained_budget=std::min(retained_budget,kPhysicsSessionBudgetBytes-16*1024*1024);
  if(stop.stop_requested()) { result.cancelled=true;return result; }
  if(definition.forces.size()>kMaxPhysicsForcesPerWorld)
    throw std::runtime_error("World exceeds "+std::to_string(kMaxPhysicsForcesPerWorld)+" forces");
  for(std::size_t i=0;i<definition.particles.size();++i) {
    const auto& system=definition.particles[i];
    if(!system.source_key||!system.make_sampler||system.owner.text().empty()||
        std::ranges::any_of(std::span{definition.particles}.first(i),[&](const auto& prior){return prior.owner==system.owner;}))
      throw std::runtime_error("Particle systems require unique owners and immutable source identities");
  }
  for(const auto& force:definition.forces) {
    if(!valid_force(force.intent)||force.fields.size()>16||force.sites.size()>8192)
      throw std::runtime_error("Invalid compiled force definition");
    for(const auto& target:force.particles)if(target.all_bodies==target.target.has_value()||
        (target.target&&(*target.target>=force.intent.targets.size()||force.intent.targets[*target.target].owner!=target.owner))||
        std::ranges::none_of(definition.particles,[&](const auto& system){return system.owner==target.owner;}))
      throw std::runtime_error("Invalid compiled particle Force target");
    if(!force.particles.empty()&&(force.sample_work==0||force.sample_work>1'000'000))
      throw std::runtime_error("Invalid compiled particle Force sample budget");
    for(const auto& site:force.sites)if(site.body>=definition.bodies.size()||!std::isfinite(site.share)||site.share<0||
        !std::isfinite(site.acceleration_share)||site.acceleration_share<0||
        !std::isfinite(site.offset.x)||!std::isfinite(site.offset.y))throw std::runtime_error("Invalid force sample site");
  }
  if (!valid_physics(definition.world) || !std::isfinite(frame) ||
      !std::isfinite(definition.fps) || definition.fps <= 0 || definition.bodies.size()+(!definition.hinges.empty()?1:0) > 2048)
    throw std::runtime_error("Invalid physics input or more than 2048 bodies in one world");
  for (const auto& body : definition.bodies) {
    const auto& m = body.initial;
    if (!valid_physics(body.intent) || !std::isfinite(m.a) || !std::isfinite(m.b) ||
        !std::isfinite(m.c) || !std::isfinite(m.d) || !std::isfinite(m.tx) || !std::isfinite(m.ty) ||
        !std::isfinite(body.radius) || body.radius < 0 ||
        !std::ranges::all_of(body.corners, [](Point p) { return std::isfinite(p.x) && std::isfinite(p.y); }))
      throw std::runtime_error("Nonfinite collision proxy");
    if(body.pieces.size()>256 || (body.radius>0 && !body.pieces.empty()))
      throw std::runtime_error("Invalid collision piece count or mixed shape representation");
    for(const auto& piece:body.pieces)
      if(piece.size()<3 || piece.size()>8 || !std::ranges::all_of(piece,[](Point p){return std::isfinite(p.x)&&std::isfinite(p.y);}))
        throw std::runtime_error("Malformed collision polygon");
    if(body.capsule) {
      if(!body.rope||body.radius<=0||!body.pieces.empty())throw std::runtime_error("Invalid capsule representation");
      for(const auto p:*body.capsule)if(!std::isfinite(p.x)||!std::isfinite(p.y)||std::hypot(p.x,p.y)/definition.world.units_per_meter>1000)throw std::runtime_error("Invalid capsule endpoints");
    }
    if(body.loom_pin&&(!definition.loom_pin_input.make_sampler||body.intent.mode!=RigidBodyMode::kinematic||
        body.radius!=0||body.capsule||!body.pieces.empty()||body.soft_body))
      throw std::runtime_error("Invalid animated Loom pin support");
    const double units = definition.world.units_per_meter;
    if (body.radius > 0 && (body.radius / units < (body.soft_body?1e-6:body.capsule?.005:.01) || body.radius / units > 1000))
      throw std::runtime_error("Circle is outside supported metric extents");
    if (std::hypot(m.tx-definition.world.origin.x,m.ty-definition.world.origin.y)/units > 10000)
      throw std::runtime_error("Body is too far from the metric origin");
    for (const auto p : body.corners)
      if (std::hypot(p.x,p.y)/units > 1000) throw std::runtime_error("Polygon exceeds metric extents");
  }
  auto found = std::ranges::find_if(impl_->worlds, [&](const auto& entry) {
    return entry->definition.world.artboard == definition.world.artboard;
  });
  if (found == impl_->worlds.end() || (*found)->definition != definition) {
    if (found != impl_->worlds.end()) impl_->worlds.erase(found);
    if (impl_->worlds.size() == 4) impl_->worlds.pop_front();
    auto world = std::make_unique<World>(); world->definition = definition;
    std::size_t others{};for(const auto& entry:impl_->worlds)others+=entry->retained_memory;
    world->session_budget=others<retained_budget?retained_budget-others:0;
    if (definition.world.multithreading) {
      world->acquire_scheduler=[state=impl_.get()] {
        if(!state->scheduler)state->scheduler=std::make_unique<Box2dTaskScheduler>();
        return state->scheduler.get();
      };
    }
    world->initialize(stop);
    if(stop.stop_requested()){result.cancelled=true;return result;}
    world->push_tick(world->capture());
    impl_->worlds.push_back(std::move(world)); ++result.world_rebuilds;
  } else if (found != std::prev(impl_->worlds.end())) {
    auto world = std::move(*found); impl_->worlds.erase(found);
    impl_->worlds.push_back(std::move(world));
  }
  auto& world = *impl_->worlds.back();
  std::size_t others{};for(const auto& entry:impl_->worlds)if(entry.get()!=&world)others+=entry->retained_memory;
  world.session_budget=others<retained_budget?retained_budget-others:0;
  if(!world.refresh_particle_samplers(definition,stop,seek)){result.cancelled=true;return result;}
  const double time = std::max(0.0, frame - definition.world.start_frame) *
                      definition.world.tick_rate / definition.fps;
  if (time > 1000000000) throw std::runtime_error("Simulation seek exceeds the supported tick range");
  const auto first = static_cast<std::int64_t>(std::floor(time));
  const double alpha = time - double(first);
  const auto last = first + (alpha > 1e-9 ? 1 : 0);
  auto cached = [&](std::int64_t tick) { return world.find_tick(tick); };
  if (!cached(first) || !cached(last)) {
    if (world.tick > first) {
      world.initialize(stop);
      if(stop.stop_requested()){impl_->worlds.pop_back();result.cancelled=true;return result;}
      world.push_tick(world.capture());
      ++result.world_rebuilds;
    }
    while (world.tick < last) {
      if (stop.stop_requested() || seek.stop_requested()) { result.cancelled = true; return result; }
      result.sampling_ms += world.inputs(stop);
      const auto step_start=std::chrono::steady_clock::now();
      if(stop.stop_requested()||(b2World_IsValid(world.id)&&!world.step(stop,result))) {
        // An interrupted external step has no complete fixed-tick pose. Discard
        // that world so a later seek cannot continue from a partial tick.
        impl_->worlds.pop_back();result.cancelled=true;return result;
      }
      world.finish_connections();
      if(world.fracture.apply(world.tick,world.scheduler)&&(!world.fluids.empty()||!world.soft_states.empty()))
        world.refresh_colliders();
      world.advance_particles(1.0/definition.world.tick_rate,stop);
      result.stepping_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-step_start).count();
      ++world.tick; ++result.replay_ticks;
      world.particle_ends=world.capture_particles();
      world.prepare_particles(stop);
      if(stop.stop_requested()){impl_->worlds.pop_back();result.cancelled=true;return result;}
      world.push_tick(world.capture());
      // Population sizes change at boundaries; the newest tick is not a valid
      // estimate of earlier frame sizes. Bound actual retained bytes, retaining
      // the two endpoints required for interpolation under the aggregate cap.
      while(world.ticks.size()>2&&(world.ticks.size()>600||world.tick_storage>256ULL*1024*1024))
        world.erase_tick(evictable_tick(world.ticks,definition));
    }
  } else ++result.cache_hits;
  if(stop.stop_requested()) { result.cancelled=true;return result; }
  const auto* a = cached(first); const auto* b = cached(last);
  const auto counters=b2World_IsValid(world.id)?b2World_GetCounters(world.id):b2Counters{};
  result.solver_bodies=counters.bodyCount-(b2World_IsValid(world.id)?world.walls.count():0);result.solver_joints=counters.jointCount;result.contacts=counters.contactCount;
  if (!a || !b) throw std::runtime_error("Physics pose cache failed to retain requested samples");
  for (std::size_t i = 0; i < definition.bodies.size(); ++i) {
    const auto& x = a->poses[i]; const auto& y = b->poses[i];
    const double blend = y.discontinuity && first != last ? 0.0 : alpha;
    const double angle = -(x.angle + blend * (y.angle - x.angle));
    const double c = std::cos(angle), s = std::sin(angle);
    const auto& original = definition.bodies[i].initial;
    const double units = definition.world.units_per_meter;
    AffineTransform matrix{c * original.a - s * original.b, s * original.a + c * original.b,
                           c * original.c - s * original.d, s * original.c + c * original.d,
      definition.world.origin.x + (x.position.x + blend * (y.position.x - x.position.x)) * units,
      definition.world.origin.y - (x.position.y + blend * (y.position.y - x.position.y)) * units};
    // Exact initial artwork is retained at/before the authored start frame.
    if (time == 0) matrix = original;
    PhysicsPose pose{definition.bodies[i].intent.owner, matrix, x.mass, x.awake, angle * 180 / pi};
    if (time > 0 && !(y.discontinuity && first != last)) {
      // Solver velocities are metric and counter-clockwise in upward Y; artboard Y points down.
      const double vx = x.velocity.x + blend * (y.velocity.x - x.velocity.x);
      const double vy = x.velocity.y + blend * (y.velocity.y - x.velocity.y);
      const double w = x.angular_velocity + blend * (y.angular_velocity - x.angular_velocity);
      pose.velocity = {vx * units, -vy * units};
      pose.angular_velocity = -w * 180 / pi;
      // Acceleration over the tick holding this frame (the previous one on an exact tick).
      const auto* from = first != last ? a : cached(first - 1);
      const auto* to = first != last ? b : a;
      if (from && to != from && !to->poses[i].discontinuity) {
        const auto& p = from->poses[i]; const auto& n = to->poses[i];
        const double rate = definition.world.tick_rate;
        pose.acceleration = {(n.velocity.x - p.velocity.x) * rate * units, -(n.velocity.y - p.velocity.y) * rate * units};
        pose.angular_acceleration = -(n.angular_velocity - p.angular_velocity) * rate * 180 / pi;
      }
    }
    result.poses.push_back(pose);
  }
  if (time > 0)
    publish_fractures(definition, a->fracture, b->fracture, first != last ? alpha : 0.0, [&](std::uint32_t source) {
      return FragmentPose{a->poses[source].position, a->poses[source].angle};
    }, result.fractures);
  result.motors=a->motors;
  result.constraints=a->constraints;
  result.particles=interpolate_particles(*a,*b,alpha,definition.world.tick_rate,world.particle_parallel_pass());
  result.warning=a->warning;
  if(frame<definition.world.start_frame)for(auto& particles:result.particles) {
    particles.particles.clear();particles.time=(frame-definition.world.start_frame)/definition.fps;
    particles.retained_bytes=particle_snapshot_bytes(particles);
  }
  for(const auto material:{PhysicsFluidMaterial::liquid,PhysicsFluidMaterial::granular})if(definition.fluid_domain(material))
    result.fluids.push_back(interpolate_fluid(definition,material,a->fluid,a->number,b->fluid,b->number,alpha,frame));
  for (const auto& entry : impl_->worlds) {
    const auto previous=result.retained_bytes;
    result.retained_bytes+=entry->particle_bytes()+entry->fracture.retained_bytes();
    for(const auto& sample:entry->ticks)for(const auto& particles:sample.particles)
      result.retained_bytes+=particles.retained_bytes;
    for(const auto& sample:entry->ticks)for(const auto& particles:sample.particle_ends)
      result.retained_bytes+=particles.retained_bytes;
    for(const auto& fluid:entry->fluids)result.retained_bytes+=fluid->retained_bytes();
    if(!entry->fluids.empty())for(const auto& tick:entry->ticks)result.retained_bytes+=sizeof(Tick)+fluid_tick_bytes(tick.fluid);
    for(const auto& identity:entry->fluid_identity)if(identity)result.retained_bytes+=identity->capacity()*sizeof(FluidIdentity);
    for(const auto& force:entry->definition.forces) {
      std::size_t bytes=sizeof(PhysicsForce)+force.sites.capacity()*sizeof(PhysicsForce::Site)+
        force.particles.capacity()*sizeof(PhysicsForce::ParticleTarget)+
        force.fields.capacity()*sizeof(PhysicsForceField)+force.intent.noise.remap.capacity()*sizeof(SplineProfilePoint);
      const auto motion_bytes=[&](const auto& inputs){
        std::size_t value=inputs.capacity()*sizeof(PhysicsTransformInput);
        for(const auto& input:inputs)for(const auto& track:input.tracks)value+=sizeof(AnimationTrack)+track.keys.capacity()*sizeof(AnimationKey);
        return value;
      };
      bytes+=motion_bytes(force.motion);
      for(const auto& field:force.fields) {
        bytes+=motion_bytes(field.motion)+(field.intent.remap.capacity()+field.intent.noise.remap.capacity()+field.noise_base.remap.capacity())*sizeof(SplineProfilePoint);
        bytes+=(field.noise_tracks.capacity()-field.noise_tracks.size())*sizeof(AnimationTrack);
        for(const auto& track:field.noise_tracks)bytes+=physics_track_bytes(track);
      }
      for(const auto& track:force.tracks)bytes+=physics_track_bytes(track);
      bytes+=physics_track_bytes(force.kind_track);
      bytes+=(force.noise_tracks.capacity()-force.noise_tracks.size())*sizeof(AnimationTrack);
      for(const auto& track:force.noise_tracks)bytes+=physics_track_bytes(track);
      bytes+=(force.remap_tracks.capacity()-force.remap_tracks.size())*sizeof(AnimationTrack);
      for(const auto& track:force.remap_tracks)bytes+=physics_track_bytes(track);
      bytes+=(force.setting_tracks.capacity()-force.setting_tracks.size())*sizeof(AnimationTrack)+
        force.intent.targets.capacity()*sizeof(ForceTarget);
      for(const auto& track:force.setting_tracks)bytes+=physics_track_bytes(track);
      for(const auto& target:force.intent.targets)bytes+=target.owner.text().capacity();
      for(const auto& target:force.particles)bytes+=target.owner.text().capacity();
      result.retained_bytes+=2*bytes; // immutable definition plus worker input storage
    }
    result.retained_bytes+=entry->ticks.size()*entry->drives.size()*sizeof(PhysicsMotorState)+entry->drives.capacity()*sizeof(World::Drive);
    result.retained_bytes+=entry->ticks.size()*entry->connections.size()*sizeof(PhysicsConstraintState)+
      entry->connections.capacity()*sizeof(World::Connection)+entry->pending_breaks.capacity()*sizeof(std::size_t)+entry->drive_strengths.capacity()*sizeof(double);
    for(const auto& c:entry->definition.hinges) {
      for(const auto& track:c.number_tracks)result.retained_bytes+=physics_track_bytes(track);
      for(const auto& track:c.flag_tracks)result.retained_bytes+=physics_track_bytes(track);
      for(const auto* fields:{&c.drive_fields,&c.break_fields}) {
        std::size_t bytes=fields->capacity()*sizeof(PhysicsForceField);
        for(const auto& f:*fields) {
          bytes+=f.motion.capacity()*sizeof(PhysicsTransformInput)+physics_track_bytes(f.strength_track)+physics_track_bytes(f.blend_track)+
            (f.intent.remap.capacity()+f.intent.noise.remap.capacity()+f.noise_base.remap.capacity())*sizeof(SplineProfilePoint);
          bytes+=(f.noise_tracks.capacity()-f.noise_tracks.size())*sizeof(AnimationTrack);
          for(const auto& track:f.noise_tracks)bytes+=physics_track_bytes(track);
          for(const auto& input:f.motion)for(const auto& track:input.tracks)bytes+=sizeof(AnimationTrack)+track.keys.capacity()*sizeof(AnimationKey);
        }
        result.retained_bytes+=2*bytes;
      }
    }
    result.retained_bytes+=(entry->impulse_fired.capacity()+7)/8+entry->pending_impulses.capacity()*sizeof(std::size_t);
    for(const auto& c:entry->definition.hinges)for(const auto& track:c.motor_tracks)result.retained_bytes+=physics_track_bytes(track);
    result.retained_bytes += entry->ticks.size() * entry->bodies.size() * sizeof(RigidPose) +
        entry->definition.bodies.size() * sizeof(CollisionBody) +
        entry->definition.hinges.capacity() * sizeof(PhysicsHinge) +
        (b2World_IsValid(entry->id)?b2World_GetCounters(entry->id).byteCount:0);
    result.retained_bytes += physics_track_bytes(entry->definition.gravity_x_track) +
        physics_track_bytes(entry->definition.gravity_y_track);
    for(const auto& track:entry->definition.wall_tracks)result.retained_bytes+=physics_track_bytes(track);
    for(const auto& r:entry->definition.ropes)result.retained_bytes+=sizeof(r)+r.bodies.capacity()*sizeof(Uuid)+r.rest.capacity()*sizeof(Point)+
        r.intervals.capacity()*sizeof(PhysicsDefinition::Rope::Interval)+(r.pinned.capacity()+r.supported.capacity())/8+
        r.moving_pins.capacity()*sizeof(PhysicsDefinition::Rope::MovingPin)+physics_track_bytes(r.stretchiness_track);
    result.retained_bytes+=entry->rope_materials.capacity()*sizeof(World::RopeMaterialConstraint)+entry->rope_wave_speeds.capacity()*sizeof(double);
    result.retained_bytes+=entry->definition.loom_pin_input.retained_bytes+entry->loom_pin_geometry_bytes+
        entry->loom_pin_positions.capacity()*sizeof(Point)+(entry->loom_pin_jumps.capacity()+7)/8;
    for(const auto& soft:entry->definition.soft_bodies) {
      const auto& mesh=soft.mesh;
      std::size_t bytes=sizeof(soft)+mesh.vertices.capacity()*sizeof(Point)+mesh.triangles.capacity()*sizeof(std::array<std::size_t,3>)+
          mesh.edges.capacity()*sizeof(std::array<std::size_t,2>)+(mesh.boundary.capacity()+mesh.boundary_ends.capacity())*sizeof(std::size_t)+soft.bodies.capacity()*sizeof(Uuid)+mesh.collision_radii.capacity()*sizeof(double);
      for(const auto& owner:soft.bodies)bytes+=owner.text().capacity();
      bytes+=soft.owner.text().capacity()+soft.parts.capacity()*sizeof(PhysicsDefinition::SoftBody::Part);
      if(soft.cloner)bytes+=soft.cloner->text().capacity();
      bytes+=mesh.skin.capacity()*sizeof(geometry::SoftBodyMesh::SkinContour);
      for(const auto& contour:mesh.skin)bytes+=contour.points.capacity()*(sizeof(geometry::SoftBodyMesh::Binding)+128);
      for(const auto& track:soft.tracks)bytes+=physics_track_bytes(track);
      // Conservatively reserve live/in-flight definitions and evaluator reconstruction.
      result.retained_bytes+=4*bytes+mesh.boundary.size()*128+
          mesh.vertices.size()*sizeof(Point)+mesh.edges.size()*sizeof(std::array<std::size_t,2>); // published mesh overlay
    }
    for(const auto& soft:entry->soft_states)result.retained_bytes+=sizeof(soft)+soft.nodes.capacity()*sizeof(b2BodyId)+
        soft.springs.capacity()*sizeof(World::SoftSpring)+soft.areas.capacity()*sizeof(World::SoftArea)+soft.body_indices.capacity()*sizeof(std::size_t)+soft.inverse_masses.capacity()*sizeof(double)+soft.rigid_velocities.capacity()*sizeof(Point);
    result.retained_bytes+=entry->soft_active_islands.capacity()*sizeof(std::uint8_t)+entry->soft_velocities.capacity()*sizeof(World::SoftVelocity)+entry->soft_contacts.capacity()*sizeof(World::SoftContact)+entry->soft_contact_cache.capacity()*sizeof(World::SoftContactCache)+entry->soft_boundary_contacts.capacity()*sizeof(b2ContactData);
    result.retained_bytes+=entry->soft_motion.capacity()*sizeof(World::SoftMotion);
    result.retained_bytes+=entry->soft_boundaries.capacity()*sizeof(World::SoftBoundary)+entry->soft_boundary_shapes.bucket_count()*sizeof(void*)+
        entry->soft_boundary_shapes.size()*(sizeof(std::uint64_t)+sizeof(std::size_t)+2*sizeof(void*));
    for(const auto& body:entry->definition.bodies) {
      result.retained_bytes+=2*(body.occurrence_path.capacity()+body.intent.owner.text().capacity()+body.intent.id.text().capacity());
      if(body.cloner)result.retained_bytes+=2*body.cloner->text().capacity();
      result.retained_bytes += physics_track_bytes(body.gravity_track) + body.motion.capacity()*sizeof(PhysicsTransformInput);
      for(const auto& input:body.motion) for(const auto& track:input.tracks)
        result.retained_bytes += sizeof(AnimationTrack) + track.keys.capacity()*sizeof(AnimationKey);
      for(const auto& piece:body.pieces) result.retained_bytes+=sizeof(piece)+piece.capacity()*sizeof(Point);
    }
    entry->retained_memory=result.retained_bytes-previous;
  }
  // Reserve 16 MiB of the session budget for the evaluator's collision proxy LRU.
  std::size_t output_bytes{};for(const auto& particles:result.particles)output_bytes+=particles.retained_bytes;
  if (result.retained_bytes+2*output_bytes > retained_budget) {
    reset(); throw std::runtime_error("Physics session exceeded its 2 GiB budget");
  }
  return result;
} catch(...) {
  // A rejected fluid/native substep may have advanced native state without a
  // complete shared tick. It must never become a continuation checkpoint.
  const auto found=std::ranges::find_if(impl_->worlds,[&](const auto& world){return world->definition.world.artboard==definition.world.artboard;});
  if(found!=impl_->worlds.end())impl_->worlds.erase(found);
  throw;
}
} // namespace vecto::core
