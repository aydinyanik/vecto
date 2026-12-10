#include "particle_geometry.hpp"
#include "particle_math.hpp"
#include "scalar_noise_evaluator.hpp"
#include <algorithm>
#include <limits>
#include <map>
#include <mutex>
#include <unordered_map>
#include <numbers>
#include <set>
#include <stdexcept>

namespace vecto::core {
namespace {
using namespace particle_math;
constexpr double radians=std::numbers::pi/180;
constexpr std::size_t state_budget=1024ULL*1024*1024;
std::uint64_t mix(std::uint64_t value) noexcept {
  value+=0x9e3779b97f4a7c15ULL;value=(value^(value>>30))*0xbf58476d1ce4e5b9ULL;
  value=(value^(value>>27))*0x94d049bb133111ebULL;return value^(value>>31);
}
std::uint64_t text_hash(std::string_view text) noexcept {
  std::uint64_t result=1469598103934665603ULL;
  for(const unsigned char ch:text){result^=ch;result*=1099511628211ULL;}return result;
}
struct Site final {ParticleBirthSite value;const ParticleEmitterGeometry* source{};double along{},across{},side{};};
std::optional<Site> choose_site(const ParticleEmissionStream& stream,const ParticleIdentity& id) {
  const auto seed=static_cast<std::uint32_t>(stream.settings.seed);
  double total=0;
  for(const auto& source:stream.geometry)total+=stream.settings.region==ParticleRegion::interior?source->area:source->length;
  if(total<=0)return {};
  double distance=particle_random(id,seed,0)*total;
  for(const auto& source:stream.geometry) {
    const auto measure=stream.settings.region==ParticleRegion::interior?source->area:source->length;
    if(measure<=0)continue;
    if(distance>=measure){distance-=measure;continue;}
    const double along=distance/measure;
    const double across=particle_random(id,seed,1),side=particle_random(id,seed,2);
    if(auto site=particle_birth_site(*source,stream.settings,along,across,side))
      return Site{*site,source.get(),along,across,side};
    return {};
  }
  return {};
}
std::shared_ptr<const ParticlePrototype> choose_prototype(const ParticleEmissionStream& stream,const ParticleIdentity& id) {
  if(stream.prototypes.empty())throw std::runtime_error("Particle prototypes are unavailable");
  std::size_t index{};
  if(stream.settings.selection==ParticleSelection::sequential)index=id.ordinal%stream.prototypes.size();
  else if(stream.settings.selection==ParticleSelection::random)
    index=std::min(stream.prototypes.size()-1,static_cast<std::size_t>(particle_random(id,static_cast<std::uint32_t>(stream.settings.seed),3)*stream.prototypes.size()));
  else {
    double total=0;for(std::size_t i=0;i<stream.prototypes.size();++i)total+=i<stream.weights.size()?stream.weights[i]:1;
    if(total<=0)throw std::runtime_error("Particle prototype weights must include a positive value");
    double choice=particle_random(id,static_cast<std::uint32_t>(stream.settings.seed),3)*total;
    for(;index+1<stream.prototypes.size();++index) {
      const double weight=index<stream.weights.size()?stream.weights[index]:1;
      if(choice<weight)break;
      choice-=weight;
    }
  }
  return stream.prototypes[index];
}
SpatialPoint spread_direction(SpatialPoint direction,double angle,double azimuth,bool spatial) {
  if(!spatial)return {direction.x*std::cos(angle)-direction.y*std::sin(angle),
                     direction.x*std::sin(angle)+direction.y*std::cos(angle),0};
  const auto side=unit(cross(direction,std::abs(direction.z)<.9?SpatialPoint{0,0,1}:SpatialPoint{0,1,0}));
  const auto up=cross(direction,side);
  return add(mul(direction,std::cos(angle)),mul(add(mul(side,std::cos(azimuth)),mul(up,std::sin(azimuth))),std::sin(angle)));
}
// Distinct birth templates referenced by a population, gathered per range and
// merged once; populations normally share very few prototypes.
std::size_t prototype_bytes(std::span<const Particle> particles,std::set<const ParticlePrototype*>& seen,
    const ParticleParallel& parallel) {
  std::mutex mutex;
  parallel(particles.size(),[&](std::size_t begin,std::size_t end) {
    std::vector<const ParticlePrototype*> local;
    for(const auto& particle:particles.subspan(begin,end-begin)) {
      const auto* prototype=particle.prototype.get();
      if(prototype&&(local.empty()||local.back()!=prototype)&&std::ranges::find(local,prototype)==local.end())
        local.push_back(prototype);
    }
    std::lock_guard lock(mutex);seen.insert(local.begin(),local.end());
  });
  std::size_t bytes{};
  for(const auto* prototype:seen)bytes+=prototype->retained_bytes;
  return bytes;
}
std::size_t intent_storage(const ParticleIntent& intent) {
  std::size_t bytes=intent.emitters.capacity()*sizeof(Uuid)+
      intent.prototype_bindings.capacity()*sizeof(ParticlePrototypeBinding)+
      intent.bursts.capacity()*sizeof(ParticleBurst);
  for(const auto& id:intent.emitters)bytes+=id.text().capacity()+1;
  if(intent.prototypes)bytes+=intent.prototypes->text().capacity()+1;
  for(const auto& binding:intent.prototype_bindings) {
    bytes+=binding.prototype.text().capacity()+1;
    if(binding.collision_proxy)bytes+=binding.collision_proxy->text().capacity()+1;
  }
  for(const auto& burst:intent.bursts)bytes+=burst.id.text().capacity()+1;
  return bytes;
}
}
const ParticleOrigin* intern_particle_origin(const Uuid& system,const Uuid& stream) {
  static std::mutex mutex;
  static std::unordered_map<std::string,std::unique_ptr<const ParticleOrigin>> origins;
  auto key=system.text();key+='/';key+=stream.text();
  std::lock_guard lock(mutex);
  auto& origin=origins[key];
  if(!origin) {
    auto value=std::make_unique<ParticleOrigin>();
    value->system=system;value->stream=stream;
    value->random_key=text_hash(system.text())^mix(text_hash(stream.text()));
    std::uint32_t render=2166136261u,force=2166136261u;std::uint64_t graph=1469598103934665603ULL;
    for(const auto* text:{&system.text(),&stream.text()}) {
      for(const unsigned char c:*text) {
        render=(render^c)*16777619u;force=(force^c)*16777619u;graph=(graph^c)*1099511628211ULL;
      }
      force=(force^0xffu)*16777619u;
    }
    value->render_prefix=render;value->force_prefix=force;value->graph_prefix=graph;
    origin=std::move(value);
  }
  return origin.get();
}
const Uuid& ParticleIdentity::system() const noexcept {
  static const Uuid empty;return origin?origin->system:empty;
}
const Uuid& ParticleIdentity::stream() const noexcept {
  static const Uuid empty;return origin?origin->stream:empty;
}
double particle_random(const ParticleIdentity& id,std::uint32_t seed,std::uint64_t channel) noexcept {
  static const auto unnamed=text_hash({})^mix(text_hash({}));
  const auto bits=mix((id.origin?id.origin->random_key:unnamed)^
      mix(id.ordinal)^mix(seed)^mix(channel+0x632be59bd9b4e019ULL));
  return static_cast<double>(bits>>11)*(1.0/9007199254740992.0);
}
struct ParticleRuntime::Impl final {
  struct Stream final {
    double credit{};
    std::uint64_t ordinal{};
    std::set<std::string> bursts;
    ParticleEmissionStream previous;
  };
  std::vector<Particle> particles;
  std::map<std::string,Stream> streams;
  std::optional<ParticleDimension> dimension;
  std::int64_t tick{std::numeric_limits<std::int64_t>::min()};
  bool enabled{};
};
ParticleRuntime::ParticleRuntime():impl_(std::make_unique<Impl>()){}
ParticleRuntime::~ParticleRuntime()=default;
ParticleRuntime::ParticleRuntime(ParticleRuntime&&) noexcept=default;
ParticleRuntime& ParticleRuntime::operator=(ParticleRuntime&&) noexcept=default;
void ParticleRuntime::reset(){*impl_=Impl{};}
std::span<Particle> ParticleRuntime::particles(){return impl_->particles;}
std::span<const Particle> ParticleRuntime::particles() const{return impl_->particles;}
std::size_t ParticleRuntime::retained_bytes(const ParticleParallel& parallel) const {
  std::size_t bytes=impl_->particles.capacity()*sizeof(Particle);
  std::set<const ParticlePrototype*> prototypes;
  std::set<const ParticleEmitterGeometry*> geometries;
  bytes+=prototype_bytes(impl_->particles,prototypes,parallel);
  for(const auto& [id,stream]:impl_->streams) {
    bytes+=id.capacity()+sizeof(stream)+stream.bursts.size()*128+
        stream.previous.geometry.capacity()*sizeof(stream.previous.geometry[0])+
        stream.previous.prototypes.capacity()*sizeof(stream.previous.prototypes[0])+
        stream.previous.weights.capacity()*sizeof(double)+intent_storage(stream.previous.settings);
    for(const auto& prototype:stream.previous.prototypes)
      if(prototype&&prototypes.insert(prototype.get()).second)bytes+=prototype->retained_bytes;
    for(const auto& geometry:stream.previous.geometry)if(geometries.insert(geometry.get()).second)bytes+=geometry->retained_bytes;
  }
  return bytes;
}
void ParticleRuntime::begin_tick(const ParticleTickInput& input,std::int64_t tick,double tick_rate,
    double fps,double start_frame,std::stop_token stop,const ParticleParallel& parallel,bool defer_fields) {
  if(!std::isfinite(tick_rate)||tick_rate<=0||!std::isfinite(fps)||fps<=0)
    throw std::runtime_error("Particle clock is invalid");
  if(tick==impl_->tick)return; // Repeated graph/scene reads never advance a tick.
  if(tick<impl_->tick)throw std::runtime_error("Particle history requires deterministic replay");
  if(!input.enabled) {reset();impl_->tick=tick;return;}
  if(!impl_->enabled||impl_->dimension!=input.settings.dimension)reset();
  impl_->enabled=true;impl_->dimension=input.settings.dimension;impl_->tick=tick;
  const double seconds=static_cast<double>(tick)/tick_rate,frame=start_frame+seconds*fps,dt=1/tick_rate;
  auto& particles=impl_->particles;
  std::erase_if(particles,[&](const auto& p){return seconds+1e-12>=p.birth_time+p.lifetime;});
  const auto limit=static_cast<std::size_t>(input.settings.count_limit);
  if(particles.size()>limit)particles.resize(limit); // chronological storage; newest retired first
  std::vector<const ParticleEmissionStream*> ordered;
  for(const auto& stream:input.streams)ordered.push_back(&stream);
  std::ranges::sort(ordered,[](const auto* a,const auto* b){return a->id.text()<b->id.text();});
  for(const auto* stream:ordered) {
    if(stop.stop_requested())throw std::runtime_error("Particle simulation cancelled");
    const auto& settings=stream->settings;
    if(!valid_particle_intent(settings))throw std::runtime_error("Particle emission settings are invalid");
    if(settings.region==ParticleRegion::interior&&settings.direction!=ParticleDirection::custom&&settings.direction!=ParticleDirection::plane_normal)
      throw std::runtime_error("Interior particles require Custom or Plane Normal direction");
    if(settings.dimension==ParticleDimension::planar&&settings.direction==ParticleDirection::plane_normal)
      throw std::runtime_error("Plane Normal direction requires 3D particles");
    auto& state=impl_->streams[stream->id.text()];
    const bool emitting=input.settings.emission_enabled&&settings.emission_enabled&&frame>=settings.start_frame&&frame<settings.end_frame;
    std::uint64_t births{};
    if(emitting) {
      state.credit+=settings.rate*stream->rate_scale*dt;
      births=static_cast<std::uint64_t>(std::floor(state.credit+1e-12));state.credit-=static_cast<double>(births);
    }
    for(const auto& burst:settings.bursts) {
      const auto event=static_cast<std::int64_t>(std::ceil((burst.frame-start_frame)*tick_rate/fps-1e-9));
      if(event==tick&&state.bursts.insert(burst.id.text()).second&&emitting&&burst.enabled)
        births+=static_cast<std::uint64_t>(burst.count);
    }
    if(births>std::numeric_limits<std::uint64_t>::max()-state.ordinal)
      throw std::runtime_error("Particle birth identity budget exhausted");
    const auto materialize=std::min<std::uint64_t>(births,limit-particles.size());
    if((particles.size()+materialize)>state_budget/sizeof(Particle))
      throw std::runtime_error("Particle live state exceeds the simulation memory budget");
    const auto first=particles.size();
    const auto* origin=intern_particle_origin(input.owner,stream->id);
    // Births depend only on their identity: stage them concurrently, then append
    // the sited ones in ordinal order exactly as a serial pass would.
    std::vector<Particle> born(materialize);
    std::vector<unsigned char> sited(materialize);
    parallel(materialize,[&](std::size_t begin,std::size_t end) {
    for(auto birth=begin;birth<end;++birth) {
      if(((birth-begin)&255)==0&&stop.stop_requested())throw std::runtime_error("Particle simulation cancelled");
      auto& particle=born[birth];particle.id={origin,state.ordinal+birth};
      const auto site=choose_site(*stream,particle.id);if(!site)continue;
      if(stream->source_identity)particle.id=ParticleIdentity(input.owner,site->source->source,particle.id.ordinal);
      const auto random=[&](std::uint64_t channel){return particle_random(particle.id,static_cast<std::uint32_t>(settings.seed),channel);};
      const auto vary=[&](double value,double amount,std::uint64_t channel){return value*(1+amount*(2*random(channel)-1));};
      particle.position=particle.rest_position=site->value.position;
      SpatialPoint direction;
      switch(settings.direction) {
        case ParticleDirection::tangent:direction=site->value.tangent;break;
        case ParticleDirection::curve_normal:direction=site->value.normal;break;
        case ParticleDirection::plane_normal:direction=site->value.plane_normal;break;
        case ParticleDirection::custom:direction=settings.direction_space==ParticleDirectionSpace::source?
            site->value.source_direction:SpatialPoint{settings.direction_x,settings.direction_y,settings.direction_z};break;
      }
      if(settings.dimension==ParticleDimension::planar){direction.z=0;particle.position.z=particle.rest_position.z=0;}
      if(length(direction)<=1e-15)throw std::runtime_error("Particle direction has zero length");
      direction=spread_direction(unit(direction),(2*random(4)-1)*settings.spread*radians*.5,
          random(5)*2*std::numbers::pi,settings.dimension==ParticleDimension::spatial);
      particle.velocity=mul(direction,vary(settings.speed,settings.speed_variation,6));
      if(settings.inherited_velocity!=0)for(const auto& previous:state.previous.geometry)
        if(previous->source==site->source->source) {
          if(const auto old=particle_birth_site(*previous,settings,site->along,site->across,site->side))
            particle.velocity=add(particle.velocity,mul(sub(site->value.position,old->position),settings.inherited_velocity/dt));
          break;
        }
      particle.prototype=choose_prototype(*stream,particle.id);
      if(settings.dimension==ParticleDimension::planar)particle.velocity.z=0;
      particle.birth_time=seconds;particle.lifetime=std::max(.0001,vary(settings.lifetime,settings.lifetime_variation,7));
      particle.initial_scale=std::max(0.,vary(settings.size,settings.size_variation,8));
      particle.scale=particle.initial_scale;
      particle.inertia=std::max(1e-12,particle.prototype->unit_inertia*particle.scale*particle.scale);
      particle.rotation=(settings.rotation+(2*random(9)-1)*settings.rotation_variation)*radians;
      particle.angular_velocity=(settings.spin+(2*random(10)-1)*settings.spin_variation)*radians;
      sited[birth]=1;
    }
    });
    particles.reserve(particles.size()+materialize);
    for(std::size_t birth=0;birth<materialize;++birth)if(sited[birth])particles.push_back(std::move(born[birth]));
    state.ordinal+=births; // Count-limit discards still consume stable identities.
    if(stream->initialize&&particles.size()>first)stream->initialize(std::span{particles}.subspan(first));
    const auto fresh=std::span{particles}.subspan(first);
    parallel(fresh.size(),[&](std::size_t begin,std::size_t end) {
      for(auto& particle:fresh.subspan(begin,end-begin)) {
        particle.initial_scale=particle.scale;
        particle.unmapped_color=particle.color;
        particle.unmapped_opacity=particle.opacity;
        particle.initial_color=modulate_color(particle.color,input.settings.color);
        particle.initial_opacity=particle.opacity*input.settings.opacity;
        particle.inertia=std::max(1e-12,particle.mass*particle.prototype->unit_inertia*particle.scale*particle.scale);
      }
    });
    state.previous=*stream;
  }
  if(input.apply_fields&&!defer_fields)input.apply_fields(particles,seconds,{});
  for(auto& particle:particles)particle.tick_start_velocity=particle.velocity;
  if(retained_bytes(parallel)>state_budget)
    throw std::runtime_error("Particle templates and live state exceed the simulation memory budget");
}
void ParticleRuntime::integrate_native(double seconds,const ParticleParallel& parallel) {
  auto& particles=impl_->particles;
  parallel(particles.size(),[&](std::size_t begin,std::size_t end) {
    for(auto index=begin;index<end;++index) {
      auto& particle=particles[index];
      particle.position=particle_math::add(particle.position,particle_math::mul(particle.velocity,seconds));
      particle.rotation+=particle.angular_velocity*seconds;
      particle.acceleration=seconds>0?particle_math::mul(particle_math::sub(particle.velocity,particle.tick_start_velocity),1/seconds):SpatialPoint{};
      if(!particle_math::finite(particle.position)||!particle_math::finite(particle.velocity)||!std::isfinite(particle.rotation))
        throw std::runtime_error("Particle integration produced a nonfinite state");
    }
  });
}
void ParticleRuntime::finish_tick(double seconds,const ParticleParallel& parallel) {
  auto& particles=impl_->particles;
  parallel(particles.size(),[&](std::size_t begin,std::size_t end) {
    for(auto& p:std::span{particles}.subspan(begin,end-begin))
      p.acceleration=seconds>0?particle_math::mul(particle_math::sub(p.velocity,p.tick_start_velocity),1/seconds):SpatialPoint{};
  });
}
std::size_t particle_frame_bytes(const ParticleFrame& frame,const ParticleParallel& parallel) {
  std::size_t bytes=sizeof(frame)+frame.particles.capacity()*sizeof(Particle);
  std::set<const ParticlePrototype*> seen;
  bytes+=prototype_bytes(frame.particles,seen,parallel);
  return bytes;
}
} // namespace vecto::core
