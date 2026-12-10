#include "particle_source_sampler.hpp"
#include "rig_pose_layer.hpp"
#include "particle_math.hpp"
#include "vecto/core/eval_context.hpp"
#include "particle_property_fields.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/action_result.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>
#include <tuple>

namespace vecto::core {
namespace {
bool within(const Document& document,Uuid child,const Uuid& root) {
  for(std::optional<Uuid> at=child;at;at=document.parent_of(*at))if(*at==root)return true;
  return false;
}
bool same_paths(const std::vector<ParticlePathPlane>& a,const std::vector<ParticlePathPlane>& b) {
  if(a.size()!=b.size())return false;
  for(std::size_t i=0;i<a.size();++i)
    if(a[i].to_metric!=b[i].to_metric||a[i].filled_region!=b[i].filled_region||
       (a[i].path!=b[i].path&&(!a[i].path||!b[i].path||*a[i].path!=*b[i].path)))return false;
  return true;
}
}
ParticleSourceSampler::ParticleSourceSampler(std::shared_ptr<const Document> document,PhysicsWorldIntent world,Uuid owner)
    :document_(std::move(document)),world_(std::move(world)),owner_(std::move(owner)) {
  for(const auto& track:document_->composed_read_animation_tracks())if(track.enabled&&!track.keys.empty()&&
      std::ranges::find(animated_,track.owner)==animated_.end())animated_.push_back(track.owner);
  evaluator_.set_quality(EvaluationQuality::final);evaluator_.set_text_cache_budget(0);
}
std::vector<DrawItem> ParticleSourceSampler::capture(const EvalContext& eval,const Document& document,const Uuid& source,double frame,std::stop_token stop) {
  if(stop.stop_requested())throw std::runtime_error("Particle source capture cancelled");
  const auto* board=document.owning_artboard(source);
  if(!board||board->id!=world_.artboard||source==owner_||within(document,owner_,source))
    throw std::runtime_error("Particle source must be an acyclic object on the same artboard");
  std::vector<DrawItem> items;GeometryEvaluationContext context;context.quality=EvaluationQuality::final;
  const auto captured=evaluator_.capture_graph_branch(eval,document,source,frame,items,context,nullptr,&graph_results_);
  if(!captured.ok)throw std::runtime_error("Particle source: "+captured.message);
  std::size_t elements{};
  for(const auto& item:items)if(item.path)elements+=item.path->elements.size();
  if(elements>200000)throw std::runtime_error("Particle source exceeds the canonical geometry budget");
  return items;
}
std::shared_ptr<const ParticleEmitterGeometry> ParticleSourceSampler::emitter(const EvalContext& eval,const Document& document,
    const Uuid& source,const ParticleIntent& settings,double frame,std::stop_token stop) {
  const auto items=capture(eval,document,source,frame,stop);
  const auto world2d=document.world_matrix(source);
  const auto local=world2d?inverse(*world2d):std::nullopt;
  const auto world3d=spatial_world(document,source);
  if(!local||!world3d)throw std::runtime_error("Particle emitter has a singular transform");
  const double units=world_.units_per_meter;
  SpatialMatrix metric;metric.m={1/units,0,0,-world_.origin.x/units,
                               0,1/units,0,-world_.origin.y/units,
                               0,0,1/units,0,0,0,0,1};
  std::vector<ParticlePathPlane> paths;
  std::map<std::tuple<const CanonicalPath*,double,double,double,double,double,double,std::string>,std::size_t> seen;
  for(const auto& item:items)if(item.path) {
    auto plane_world=*world3d;auto plane_inverse=*local;
    if(item.clone_occurrences.empty()&&within(document,item.source,source)) {
      const auto item_world=document.world_matrix(item.source);
      const auto item_inverse=item_world?inverse(*item_world):std::nullopt;
      const auto item_spatial=spatial_world(document,item.source);
      if(item_inverse&&item_spatial){plane_world=*item_spatial;plane_inverse=*item_inverse;}
    }
    const auto m=compose(plane_inverse,item.world_matrix);
    // A filled path can use the stroke paint pass. Canonical region eligibility
    // is independent of that renderer-facing appearance role.
    const bool filled=item.canonical_filled_region;
    const auto [at,inserted]=seen.emplace(std::tuple{item.path.get(),m.a,m.b,m.c,m.d,m.tx,m.ty,item.source.text()},paths.size());
    if(!inserted){paths[at->second].filled_region|=filled;continue;}
    paths.push_back({item.path,compose(metric,compose(plane_world,spatial_matrix(m))),filled});
  }
  return prepare_emitter(source,std::move(paths),settings,stop);
}
std::shared_ptr<const ParticleEmitterGeometry> ParticleSourceSampler::prepare_emitter(const Uuid& source,
    std::vector<ParticlePathPlane> paths,const ParticleIntent& settings,std::stop_token stop) {
  auto& cached=emitters_[source.text()];
  const SpatialPoint custom{settings.direction_x,settings.direction_y,settings.direction_z};
  if(!cached.geometry||cached.dimension!=settings.dimension||cached.region!=settings.region||cached.custom!=custom||!same_paths(cached.paths,paths)) {
    cached.geometry=prepare_particle_emitter(source,paths,settings,stop);cached.paths=std::move(paths);
    cached.dimension=settings.dimension;cached.region=settings.region;cached.custom=custom;
  }
  return cached.geometry;
}
void ParticleSourceSampler::circle_prototype(const Document& document,const Uuid& owner,ParticleEmissionStream& stream) {
  auto paint=particle_circle_items(document,owner,stream.settings.radius);
  auto& circle=circles_[stream.id.text()];
  if(!circle||circle->circle_radius!=stream.settings.radius||!circle->items||!same_particle_items(*circle->items,*paint))
    circle=particle_circle_prototype(owner,stream.settings.radius,world_.units_per_meter,std::move(paint));
  stream.prototypes.push_back(circle);stream.weights.push_back(1);
}
void ParticleSourceSampler::prototypes(const EvalContext& eval,const Document& document,const GenerateModifierIntent& owner,
    ParticleEmissionStream& stream,double frame,std::stop_token stop) {
  const auto& settings=stream.settings;
  const auto* collection=settings.prototypes?document.find_group(*settings.prototypes):nullptr;
  if(settings.prototypes&&!collection)throw std::runtime_error("The assigned particle prototype collection is unavailable");
  if(!collection||collection->children.empty()) {
    circle_prototype(document,owner.id,stream);return;
  }
  const auto collection_world=document.world_matrix(collection->id);
  const auto collection_inverse=collection_world?inverse(*collection_world):std::nullopt;
  if(!collection_inverse)throw std::runtime_error("Particle prototype collection has a singular transform");
  const auto* physics=document.physics.rigid_body(owner.id);
  for(const auto& candidate:collection->children) {
    auto visible=capture(eval,document,candidate,frame,stop);auto collision=visible;
    const auto binding=std::ranges::find(settings.prototype_bindings,candidate,&ParticlePrototypeBinding::prototype);
    if(binding!=settings.prototype_bindings.end()&&binding->collision_proxy) {
      const auto& proxy=*binding->collision_proxy;
      if(proxy==candidate||!within(document,proxy,candidate))throw std::runtime_error("Particle collision proxy must be a child of its prototype");
      collision=capture(eval,document,proxy,frame,stop);
      std::erase_if(visible,[&](const auto& item){return within(document,item.source,proxy)||within(document,item.owner,proxy);});
    }
    auto& cached=prototypes_[candidate.text()];const auto physical=physics?std::optional{*physics}:std::nullopt;
    if(!cached.prototype||cached.collection_inverse!=*collection_inverse||cached.physics!=physical||
       !same_particle_items(cached.visible,visible)||!same_particle_items(cached.collision,collision)) {
      cached.prototype=prepare_particle_prototype(candidate,visible,collision,*collection_inverse,physics,world_.units_per_meter,stop);
      cached.visible=std::move(visible);cached.collision=std::move(collision);
      cached.collection_inverse=*collection_inverse;cached.physics=physical;
    }
    stream.prototypes.push_back(cached.prototype);
    stream.weights.push_back(binding==settings.prototype_bindings.end()?1:binding->weight);
  }
}
ParticleTickInput ParticleSourceSampler::sample(double frame,std::stop_token stop) {
  if(stop.stop_requested())throw std::runtime_error("Particle sampling cancelled");
  auto sampled=std::make_shared<Document>(sampled_document_at_frame(*document_,frame,++revision_,animated_).scratch());
  graph_results_=evaluate_node_graphs(*sampled,frame,document_.get(),&graph_cache_);
  apply_graph_writes(*sampled,graph_results_.writes,revision_,animated_);
  (void)apply_rig_poses(*sampled,revision_);
  const auto* owner=sampled->find_generate_modifier(owner_);
  if(!owner||owner->kind!=GenerateModifierKind::particle_system)throw std::runtime_error("Particle system owner is unavailable");
  ParticleTickInput result;result.owner=owner_;result.enabled=owner->enabled;result.settings=owner->particles;
  if(const auto* physics=sampled->physics.rigid_body(owner_))result.physics=*physics;
  if(!result.enabled)return result;
  // Discarded diagnostics: the tick reports its own failures.
  EvalDiagnostics diagnostics;
  EvalContext fields;
  fields.authored=document_.get();fields.sampled=sampled.get();fields.frame=frame;fields.diagnostics=&diagnostics;
  if(!graph_streams(fields,*sampled,*owner,frame,stop,result)) {
   auto sources=owner->particles.emitters;
  if(sources.empty())for(const auto& child:owner->children)
    if(child!=owner->particles.prototypes&&!sampled->find_field(child)&&!sampled->physics.find_physics_force(child)&&!sampled->find_effector(child)&&
       !sampled->masks.find(child))sources.push_back(child);
  if(sources.empty())throw std::runtime_error("Particle System has no emitter shapes");
  std::ranges::sort(sources,{},&Uuid::text);
   ParticleEmissionStream stream;stream.id=sources.size()==1?sources.front():owner_;
   stream.settings=owner->particles;stream.source_identity=true;
   for(const auto& source:sources)stream.geometry.push_back(emitter(fields,*sampled,source,stream.settings,frame,stop));
   prototypes(fields,*sampled,*owner,stream,frame,stop);
   result.streams.push_back(std::move(stream));
  }
  std::set<const ParticleEmitterGeometry*> geometry;std::set<const ParticlePrototype*> templates;
  for(const auto& stream:result.streams) {
    double measure{};
    for(const auto& source:stream.geometry)measure+=stream.settings.region==ParticleRegion::interior?source->area:source->length;
    if(measure<=0) {
      if(!result.diagnostic.empty())result.diagnostic+='\n';
      result.diagnostic+=stream.settings.region==ParticleRegion::interior?
          "Particle emitter has no eligible filled interior":"Particle emitter is empty or entirely degenerate";
    }
    for(const auto& source:stream.geometry)if(geometry.insert(source.get()).second)result.retained_bytes+=source->retained_bytes;
    for(const auto& prototype:stream.prototypes)if(templates.insert(prototype.get()).second)result.retained_bytes+=prototype->retained_bytes;
  }
  if(result.retained_bytes>32*1024*1024)throw std::runtime_error("Particle inputs exceed the shared template memory budget");
  auto point_cache=make_point_source_cache();
  std::set<std::string> resolving_points;
  PointSourceResolver points=[&](const Uuid& source)->std::shared_ptr<const EvaluatedPointSource> {
    if(!resolving_points.insert(source.text()).second)throw std::runtime_error("Point Field source contains a dependency cycle");
    std::vector<DrawItem> geometry;
    if(const auto* generator=sampled->find_point_generator(source)) {
      const auto reference=point_generation_reference(*generator);
      if(reference&&!sampled->point_source(*reference))geometry=capture(fields,*sampled,*reference,frame,stop);
    }
    const auto* board=sampled->owning_artboard(source);  // the source's own artboard clock
    const double fps=board?board->timeline.fps:sampled->timeline().fps;
    auto cloud=evaluate_point_source(fields,*sampled,source,geometry,*point_cache,EvaluationQuality::final,points,{},frame/fps);
    resolving_points.erase(source.text());return cloud;
  };
  prepare_particle_property_fields(fields,result,sampled,world_,[&](const Uuid& source,bool) {
    const auto cloud=points(source);return cloud?point_field_cloud(*sampled,source,*cloud):nullptr;
  });
  return result;
}
} // namespace vecto::core
