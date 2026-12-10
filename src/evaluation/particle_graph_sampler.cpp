#include "particle_source_sampler.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/particle_output.hpp"
#include <stdexcept>

namespace vecto::core {
bool ParticleSourceSampler::graph_streams(const EvalContext& eval,const Document& document,const GenerateModifierIntent& owner,
    double frame,std::stop_token stop,ParticleTickInput& result) {
  const auto evaluated=evaluate_graph_particle_recipe(document,owner.id,frame,document_.get(),&graph_cache_);
  if(!evaluated.present)return false;
  if(!evaluated.recipe)throw std::runtime_error(evaluated.diagnostic);
  const auto& recipe=*evaluated.recipe;
  result.settings=recipe.settings;
  const auto world=spatial_world(document,owner.id);
  if(!world)throw std::runtime_error("Particle graph has an unavailable source transform");
  const double units=world_.units_per_meter;
  SpatialMatrix metric;metric.m={1/units,0,0,-world_.origin.x/units,
                               0,1/units,0,-world_.origin.y/units,
                               0,0,1/units,0,0,0,0,1};
  const auto* physics=document.physics.rigid_body(owner.id);
  for(const auto& input:recipe.streams) {
    if(stop.stop_requested())throw std::runtime_error("Particle graph preparation cancelled");
    if(!input.geometry)throw std::runtime_error("Particle graph emitter geometry is unavailable");
    ParticleEmissionStream stream;stream.id=input.id;stream.settings=input.settings;
    stream.settings.dimension=result.settings.dimension;
    stream.settings.count_limit=result.settings.count_limit;
    std::vector<ParticlePathPlane> paths;
    for(const auto& member:input.geometry->members)if(member.path)
      paths.push_back({member.path,compose(metric,compose(*world,spatial_matrix(member.local_matrix))),member.filled_region});
    stream.geometry.push_back(prepare_emitter(input.id,std::move(paths),stream.settings,stop));
    if(!input.prototypes)prototypes(eval,document,owner,stream,frame,stop);
    else if(input.prototypes->entries.empty()) {
      circle_prototype(document,owner.id,stream);
    } else for(const auto& artwork:input.prototypes->entries) {
      if(!artwork.geometry)throw std::runtime_error("Particle graph prototype geometry is unavailable");
      std::vector<DrawItem> visible;
      for(const auto& member:artwork.geometry->members)if(member.path) {
        DrawItem item;item.owner=owner.id;item.source=artwork.id;item.path=member.path;
        item.canonical_filled_region=member.filled_region;
        item.world_matrix=member.local_matrix;item.local_bounds=member.path->bounds;
        item.transformed_bounds=item.visual_bounds=transformed_bounds(member.path->bounds,item.world_matrix);
        if(artwork.color) {
          AppearanceEntry fill;fill.id=artwork.id;fill.color=*artwork.color;fill.kind=AppearanceEntryKind::fill;
          item.color=*artwork.color;item.appearance_resolved=true;
          item.appearance_program.push_back(evaluate_appearance_entry(fill,{},owner.id));
        } else apply_appearance_program(document,owner.id,item);
        visible.push_back(std::move(item));
      }
      auto& cached=prototypes_[artwork.id.text()];const auto physical=physics?std::optional{*physics}:std::nullopt;
      if(!cached.prototype||cached.collection_inverse!=AffineTransform{}||cached.physics!=physical||
          !same_particle_items(cached.visible,visible)) {
        cached.prototype=prepare_particle_prototype(artwork.id,visible,visible,{},physics,units,stop);
        cached.visible=std::move(visible);cached.collision.clear();cached.collection_inverse={};cached.physics=physical;
      }
      stream.prototypes.push_back(cached.prototype);stream.weights.push_back(artwork.weight);
    }
    stream.initialize=[initialize=input.initialize,opacity=input.settings.opacity](std::span<Particle> particles) {
      for(auto& particle:particles) {
        particle.opacity=opacity;
        if(initialize)initialize(particle,particle.id.ordinal);
      }
    };
    result.streams.push_back(std::move(stream));
  }
  return true;
}
} // namespace vecto::core
