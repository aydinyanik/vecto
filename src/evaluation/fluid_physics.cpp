#include "fluid_physics.hpp"
#include "draw_item_paint.hpp"
#include "fluid_shape_seed.hpp"
#include "vecto/core/particle_physics.hpp"
#include "point_source_evaluator.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/fluid_grid.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/frame_document.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <stdexcept>

namespace vecto::core {
namespace {
bool active(const Document& document,const Uuid& id) {
  for(std::optional<Uuid> cursor=id;cursor;cursor=document.parent_of(*cursor))
    if(const auto* object=document.object_of(*cursor);object&&!object->enabled)return false;
  return true;
}
std::string label(const FluidIntent& fluid){return std::string(fluid_material_label(fluid.material));}
}
FluidSourceNodes fluid_source_nodes(const Document& document,const FluidIntent& fluid) {
  FluidSourceNodes result;
  if(fluid.source){result.points.push_back(*fluid.source);return result;}
  const auto visit=[&](auto&& self,const Uuid& id)->void {
    if(id!=fluid.owner&&(document.physics.rigid_body(id)||document.physics.rope(id)||document.physics.fluid(id)))return;
    if(document.point_source(id)){result.points.push_back(id);return;}
    if(particle_physics_owner(document,id)){result.particles.push_back(id);return;}
    if(document.physics.fluid_shape_source(id)){result.shapes.push_back(id);return;}
    if(document.find_generate_modifier(id))return;
    if(const auto* children=document.children_of(id))for(const auto& child:*children)self(self,child);
  };
  visit(visit,fluid.owner);
  return result;
}
namespace {
// The source's filled region and stroked outline in metric y-up axes.
FluidShapeSource shape_source(const Document& document,const Uuid& source,double frame,
    const AffineTransform& to_board,double board_height,double units,RectangleEvaluator& evaluator) {
  std::vector<DrawItem> items;GeometryEvaluationContext context;context.quality=EvaluationQuality::final;
  const auto captured=evaluator.capture_graph_branch({},document,source,frame,items,context);
  if(!captured.ok)throw std::runtime_error("FLIP: shape-source capture failed: "+captured.message);
  const AffineTransform metric{1/units,0,0,-1/units,0,board_height/units};
  const double tolerance=.1/units; // sub-pixel: the first frame matches the source exactly
  FluidShapeSource result;result.id=source;
  std::vector<std::shared_ptr<const CanonicalPath>> fills;
  // Fills resolve in artboard space, where authored coordinates are exact for
  // the single-precision boolean backend; metric conversion stays double.
  for(const auto& item:items) {
    if(!item.path||!item.paint_visible||!item.image_key.empty())continue;
    const auto matrix=compose(metric,compose(to_board,item.world_matrix));
    if(paints(item,AppearanceEntryKind::fill)) {
      auto path=transform_canonical_path(item.path,compose(to_board,item.world_matrix));
      if(std::ranges::none_of(fills,[&](const auto& other){return other->elements==path->elements&&other->fill_rule==path->fill_rule;}))
        fills.push_back(std::move(path));
    }
    if(paints(item,AppearanceEntryKind::stroke))
      for(auto& line:flatten_fluid_contours(*item.path,matrix,tolerance,true))result.outline.push_back(std::move(line));
  }
  if(fills.empty())return result;
  // Overlapping fills and self-intersections resolve to one nonzero region.
  std::shared_ptr<const CanonicalPath> region=fills.front();
  if(robust_boolean_backend_available()) {
    auto resolved=fills.size()>1?evaluate_boolean_paths(fills,BooleanMode::union_):normalize_canonical_fill(*fills.front());
    if(resolved.path&&!resolved.warning)region=resolved.path;
  }
  result.fill=flatten_fluid_contours(*region,metric,tolerance,false);
  return result;
}
struct Seed { std::vector<PhysicsFluidParticle> particles; std::shared_ptr<const PhysicsFluidShards> shards; };
Seed seed(const Document& authored,const Uuid& owner,const PhysicsDefinition& definition,
    double frame,std::uint64_t interval,std::stop_token stop) {
  const auto document=sampled_document_at_frame(authored,frame,0,{},true);
  const auto* fluid=document->physics.fluid(owner);
  if(!fluid)return {};
  const auto* board=document->find_artboard(definition.world.artboard);
  const auto to_board=inverse(affine_from(board->transform));
  if(!to_board)throw std::runtime_error("FLIP: singular artboard transform");
  PhysicsFluidSettings grid;
  const double units=definition.world.units_per_meter;
  fit_fluid_grid(grid,board->width/units,board->height/units,fluid->cell_size/units);
  const int columns=grid.columns*2,rows=grid.rows*2;
  const double spacing=grid.cell_size*.5,radius=fluid->seed_radius/units;
  const Point velocity{fluid->velocity_x/units,-fluid->velocity_y/units};
  std::vector<unsigned char> occupied(std::size_t(columns)*rows);
  std::size_t work{};
  RectangleEvaluator evaluator;
  std::vector<Uuid> simulated;
  for(const auto& body:authored.physics.rigid_bodies())simulated.push_back(body.owner);
  for(const auto& rope:authored.physics.ropes())simulated.push_back(rope.owner);
  for(const auto& tag:authored.physics.fluids())if(tag.owner!=owner)simulated.push_back(tag.owner);
  auto dependencies=[&](const Uuid& source) {
    if(point_source_depends_on(authored,source,simulated,owner))throw std::runtime_error("FLIP: source depends on simulated geometry");
    for(const auto& track:authored.raw_only_animation_tracks())if(track.owner==source)for(const auto& key:track.keys)
      if(const auto* value=std::get_if<std::string>(&key.value);value&&is_uuid_v7(*value)) {
        const Uuid target{*value};
        if(point_source_depends_on(authored,target,simulated,owner)||
            authored.physics.fluid(target))
          throw std::runtime_error("FLIP: retained source key depends on simulation");
      }
  };
  if(const auto* track=authored.find_raw_only_animation_track(owner,"fluid.source"))for(const auto& key:track->keys)
    if(const auto* id=std::get_if<std::string>(&key.value);id&&!id->empty())dependencies(Uuid{*id});
  const auto inputs=fluid_source_nodes(*document,*fluid);
  const bool enabled=fluid->enabled&&active(document,owner);
  Seed result;
  // Shapes claim their lattice sites first, as exact shards of their fill.
  std::vector<FluidShapeSource> shapes;
  for(const auto& source:inputs.shapes) {
    if(stop.stop_requested())return {};
    if(document->owning_artboard(source)!=board)throw std::runtime_error("FLIP: shape source must be in the same artboard");
    dependencies(source);
    if(!enabled||!active(document,source))continue;
    shapes.push_back(shape_source(document,source,frame,*to_board,board->height,units,evaluator));
  }
  if(!shapes.empty()) {
    auto shards=std::make_shared<PhysicsFluidShards>();
    seed_fluid_shapes(shapes,{columns,rows,spacing,interval,velocity},occupied,result.particles,*shards,stop);
    shards->build_index();result.shards=std::move(shards);
  }
  std::vector<unsigned char> points(occupied.size());
  for(const auto& source:inputs.points) {
    if(stop.stop_requested())return {};
    if(!document->point_source(source)||document->owning_artboard(source)!=board)
      throw std::runtime_error("FLIP: source must be a Point Cloud or Point Generator in the same artboard");
    dependencies(source);
    if(!enabled||!active(document,source))continue;
    std::vector<DrawItem> unused;std::shared_ptr<const EvaluatedPointSource> captured_points;
    GeometryEvaluationContext context;context.quality=EvaluationQuality::final;
    const auto captured=evaluator.capture_graph_branch({},document,source,frame,unused,context,&captured_points);
    if(!captured.ok||!captured_points||captured_points->warning)throw std::runtime_error("FLIP: point-source capture failed: "+
        (captured_points&&captured_points->warning?*captured_points->warning:captured.message));
    const auto world=document->world_matrix(source);if(!world)throw std::runtime_error("FLIP: missing source transform");
    const auto matrix=compose(*to_board,*world);
    for(const auto& point:captured_points->points) {
      if(stop.stop_requested())return {};
      auto center=transform_point(matrix,point.position);center={center.x/units,(board->height-center.y)/units};
      const int x0=int(std::clamp(std::floor((center.x-radius)/spacing),0.,double(columns)));
      const int y0=int(std::clamp(std::floor((center.y-radius)/spacing),0.,double(rows)));
      const int x1=int(std::clamp(std::ceil((center.x+radius)/spacing),0.,double(columns)));
      const int y1=int(std::clamp(std::ceil((center.y+radius)/spacing),0.,double(rows)));
      work+=std::size_t(x1-x0)*(y1-y0);
      if(work>32*1024*1024)throw std::runtime_error("FLIP: seed union exceeds the work budget; reduce source points or radius");
      for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x)
        if(std::hypot((x+.5)*spacing-center.x,(y+.5)*spacing-center.y)<=radius)points[std::size_t(y)*columns+x]=1;
    }
  }
  for(int y=0;y<rows;++y)for(int x=0;x<columns;++x) {
    const auto cell=std::size_t(y)*columns+x;
    if(!points[cell]||occupied[cell])continue;
    if(result.particles.size()>=kFluidMaxParticles)throw std::runtime_error("FLIP: sources exceed 65536 particles; increase Target Cell Size");
    result.particles.push_back({{(x+.5)*spacing,(y+.5)*spacing},velocity,spacing*spacing,interval*kFluidMaxParticles+cell+1});
  }
  for(const auto& system:inputs.particles) {
    if(document->owning_artboard(system)!=board)throw std::runtime_error("FLIP: particle source must be in the same artboard");
    if(document->physics.rigid_body(system))
      throw std::runtime_error("FLIP: remove the Physics tag from the particle system to use it as a "+label(*fluid)+" source");
    const auto* generate=document->find_generate_modifier(system);
    if(generate&&generate->particles.dimension==ParticleDimension::spatial)
      throw std::runtime_error("FLIP: "+label(*fluid)+" particle sources must be planar");
  }
  return result;
}
void compile_domain(const Document& document,PhysicsDefinition& definition,FluidMaterial material,std::stop_token stop) {
  const FluidIntent* owner{};
  for(const auto& tag:document.physics.fluids()) {
    if(tag.material!=material||particle_physics_source(document,tag.owner))continue;
    const auto* board=document.owning_artboard(tag.owner);if(!board||board->id!=definition.world.artboard)continue;
    bool can_enable=tag.enabled&&active(document,tag.owner);
    if(const auto* track=document.find_raw_only_animation_track(tag.owner,"fluid.enabled");track&&track->enabled&&!track->keys.empty())can_enable=true;
    for(std::optional<Uuid> cursor=tag.owner;cursor;cursor=document.parent_of(*cursor))
      if(const auto* track=document.find_raw_only_animation_track(*cursor,"node.enabled");track&&track->enabled&&!track->keys.empty())can_enable=true;
    if(!can_enable)continue;
    if(owner)throw std::runtime_error("FLIP: one "+label(tag)+" domain is supported per artboard; apply one "+label(tag)+
        " tag to a Group containing the sources");
    owner=&tag;
  }
  if(!owner)return;
  const auto* board=document.find_artboard(definition.world.artboard);
  const double units=definition.world.units_per_meter;
  PhysicsFluidDefinition fluid;fluid.owner=owner->owner;
  fluid.metric_origin={-definition.world.origin.x/units,(definition.world.origin.y-board->height)/units};
  fit_fluid_grid(fluid.settings,board->width/units,board->height/units,owner->cell_size/units);
  fluid.settings.density=owner->density*units*units;fluid.settings.flip_ratio=owner->flip_ratio;
  fluid.settings.material=material==FluidMaterial::granular?PhysicsFluidMaterial::granular:PhysicsFluidMaterial::liquid;
  fluid.settings.friction=std::tan(owner->friction_angle*std::numbers::pi/180);fluid.settings.cohesion=owner->cohesion;
  fluid.settings.foam_speed=owner->foam_speed/units;fluid.settings.foam_lifetime=owner->foam_lifetime;
  fluid.settings.data_time_smoothing=owner->data_time_smoothing;fluid.settings.record_data=owner->record_data;
  std::set<double> boundaries{static_cast<double>(definition.world.start_frame)};
  const auto add_boundaries=[&](const Uuid& id,std::string_view property) {
    if(const auto* track=document.find_raw_only_animation_track(id,property);track&&track->enabled) {
      if(track->keys.size()>1&&(track->settings.before!=AnimationExtrapolation::hold||track->settings.after!=AnimationExtrapolation::hold))
        throw std::runtime_error("FLIP: repeated enabled intervals require replay-time seeding; use explicit enabled keys in this increment");
      for(const auto& key:track->keys)if(key.frame>definition.world.start_frame)boundaries.insert(key.frame);
    }
  };
  add_boundaries(owner->owner,"fluid.enabled");
  for(std::optional<Uuid> cursor=owner->owner;cursor;cursor=document.parent_of(*cursor))add_boundaries(*cursor,"node.enabled");
  if(boundaries.size()>128)throw std::runtime_error("FLIP: more than 128 initial-fill intervals");
  std::size_t bytes{};std::uint64_t interval{};std::optional<bool> previous;
  for(const auto frame:boundaries) {
    const auto sampled=sampled_document_at_frame(document,frame,0,{},true);
    const bool enabled=sampled->physics.fluid(owner->owner)->enabled&&active(sampled,owner->owner);
    if(previous&&*previous==enabled)continue;
    previous=enabled;
    auto filled=seed(document,owner->owner,definition,frame,interval++,stop);
    bytes+=filled.particles.capacity()*sizeof(PhysicsFluidParticle)+(filled.shards?filled.shards->bytes():0);
    if(bytes>kPhysicsDefinitionBudgetBytes/4)throw std::runtime_error("FLIP: initial-fill snapshots exceed the world input budget");
    fluid.activations.push_back({frame,enabled,std::move(filled.particles),std::move(filled.shards)});
  }
  fluid.seed=fluid.activations.front().seed;
  for(const auto& system:fluid_source_nodes(document,*owner).particles)
    if(std::ranges::find(definition.particles,system,&ParticleSystemDefinition::owner)!=definition.particles.end())
      fluid.particle_systems.push_back(system);
  constexpr std::array<std::string_view,9> names{"fluid.cell_size","fluid.density","fluid.flip_ratio","fluid.friction_angle",
      "fluid.cohesion","fluid.foam_speed","fluid.foam_lifetime","fluid.data_time_smoothing","fluid.record_data"};
  auto& tracks=material==FluidMaterial::granular?definition.granular_tracks:definition.fluid_tracks;
  for(std::size_t i=0;i<names.size();++i)if(const auto* track=document.find_raw_only_animation_track(owner->owner,names[i]);track&&track->enabled)
    tracks[i]=*track;
  (material==FluidMaterial::granular?definition.granular:definition.fluid)=std::move(fluid);
}
}
void append_fluid_physics(const Document& document,PhysicsDefinition& definition,std::string& warning,std::stop_token stop) {
  for(const auto material:{FluidMaterial::liquid,FluidMaterial::granular})try {
    compile_domain(document,definition,material,stop);
  } catch(const std::exception& error) {
    if(!warning.empty())warning+='\n';
    warning+=error.what();
    if(material==FluidMaterial::granular){definition.granular.reset();definition.granular_tracks={};}
    else {definition.fluid.reset();definition.fluid_tracks={};}
  }
  // A particle system has one motion owner.
  if(definition.fluid&&definition.granular)for(const auto& system:definition.granular->particle_systems)
    if(std::ranges::find(definition.fluid->particle_systems,system)!=definition.fluid->particle_systems.end()) {
      if(!warning.empty())warning+='\n';
      warning+="FLIP: a particle system can feed either FLIP Fluid or Granular, not both";
      definition.granular.reset();definition.granular_tracks={};break;
    }
}
} // namespace vecto::core
