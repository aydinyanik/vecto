#include "vecto/core/modifier_input.hpp"
#include "point_source_evaluator.hpp"
#include "cloner_placement_evaluator.hpp"
#include "distribution_layout.hpp"
#include "effector_field_evaluator.hpp"
#include "vecto/core/point_population.hpp"
#include "point_source_grid_snap.hpp"
#include <unordered_set>
namespace vecto::core {
struct PointSourceCache {
  struct Entry {
    PointGenerationIntent settings;
    EvaluationQuality quality{};
    AffineTransform inverse;
    std::vector<std::shared_ptr<const CanonicalPath>> paths;
    std::vector<AffineTransform> matrices;
    ClonerPlacementResult raw;
    std::vector<AffineTransform> framed;
    bool initialized{};
    std::vector<std::shared_ptr<EvaluatedPointSource>> outputs;
  };
  std::unordered_map<Uuid,Entry> entries;
};
std::shared_ptr<PointSourceCache> make_point_source_cache(){return std::make_shared<PointSourceCache>();}
std::shared_ptr<const EvaluatedPointSource> evaluate_point_source(const EvalContext& eval,const Document& document,const Uuid& id,
    std::span<const DrawItem> input,PointSourceCache& cache,
    EvaluationQuality quality,const PointSourceResolver& points,const AppearanceProbeResolver& probe,double time_seconds,const SoundAudioResolver& audio) {
  if(!cache.entries.contains(id)&&cache.entries.size()>=4)cache.entries.erase(cache.entries.begin());
  auto& entry=cache.entries[id];
  auto available=std::ranges::find_if(entry.outputs,[](const auto& p){return p.use_count()==1;});
  auto output=available!=entry.outputs.end()?*available:std::make_shared<EvaluatedPointSource>();
  if(available==entry.outputs.end()&&entry.outputs.size()<3)entry.outputs.push_back(output);
  output->bounds.reset();output->warning.reset();
  const auto* source=document.point_source(id);const auto world=document.world_matrix(id);
  const auto inv=world?inverse(*world):std::nullopt;
  if(!source||!source->enabled){output->points.clear();return output;}
  if(!inv){output->points.clear();output->warning="Point source transform is singular";return output;}
  Point origin{};
  std::optional<AffineTransform> area_frame;
  ClonerPlacementResult manual;
  ClonerPlacementResult* population=&manual;
  if(const auto* cloud=document.find_point_cloud(id)) {
    manual.attributes=cloud->points;manual.transforms.reserve(cloud->points.size());manual.random_indices.reserve(cloud->points.size());
    for(const auto& p:cloud->points) {
      manual.transforms.push_back(point_matrix(p));std::uint32_t hash=2166136261u;
      for(unsigned char c:p.id.text()){hash^=c;hash*=16777619u;}manual.random_indices.push_back(hash);
    }
  } else if(const auto* generator=document.find_point_generator(id)) {
    const auto& settings=static_cast<const PointGenerationIntent&>(*generator);
    const bool area_reference=settings.cloner_distribution==ClonerDistribution::grid &&
        settings.cloner_area_shape==ClonerAreaShape::reference;
    const auto reference_world=area_reference && settings.cloner_area_reference
        ? document.world_matrix(*settings.cloner_area_reference) : std::nullopt;
    const auto reference_inverse=reference_world?inverse(*reference_world):std::nullopt;
    if(area_reference && !reference_inverse) {
      output->points.clear();output->warning="Area reference is missing or its transform is singular";return output;
    }
    if(reference_world)area_frame=compose(*inv,*reference_world);
    std::vector<std::shared_ptr<const CanonicalPath>> paths;std::vector<AffineTransform> matrices;
    for(const auto& item:input) {
      paths.push_back(item.path);
      matrices.push_back(reference_world && item.world_matrix==*reference_world?AffineTransform{}:
          compose(reference_inverse.value_or(*inv),item.world_matrix));
    }
    if(!area_reference && !matrices.empty()){origin={matrices.front().tx,matrices.front().ty};for(auto& m:matrices){m.tx-=origin.x;m.ty-=origin.y;}}
    const bool referenced_points=settings.cloner_distribution==ClonerDistribution::point_cloud;
    const bool moving_path = settings.cloner_distribution == ClonerDistribution::path &&
        (settings.cloner_path_speed != 0 || settings.cloner_path_speed_variation != 0);
    if(!entry.initialized||referenced_points||moving_path||entry.settings!=settings||entry.quality!=quality||
        entry.paths!=paths||entry.matrices!=matrices) {
      entry.settings=settings;entry.quality=quality;entry.inverse=*inv;
      entry.paths=std::move(paths);entry.matrices=std::move(matrices);entry.initialized=true;
      const GeometryReferenceResolver geometry=[&](const Uuid&){
        std::vector<DrawItem> local(input.begin(),input.end());
        if(!area_reference)for(std::size_t i=0;i<local.size();++i)local[i].world_matrix=entry.matrices[i];
        return local;
      };
      entry.raw=evaluate_point_placements(document,settings,reference_inverse.value_or(referenced_points?*inv:AffineTransform{}), {},points,geometry,quality,time_seconds);
      if(entry.raw.attributes.empty())entry.raw.attributes.resize(entry.raw.transforms.size());
      for(std::size_t i=0;i<entry.raw.attributes.size();++i) {
        auto& p=entry.raw.attributes[i];p.id=Uuid{id.text()+"/point/"+std::to_string(entry.raw.random_indices[i])};
        // Procedural populations already publish stable member identities. Give
        // those members source-local correspondence IDs before Effector culling.
        // Referenced populations retain their original IDs, including gaps.
        if(!referenced_points)p.point_id=entry.raw.random_indices[i]+1;
        p.value*=settings.cloner_value;p.opacity*=settings.cloner_opacity;
        p.color=modulate_color(p.color,settings.cloner_color);
      }
    }
    population=&entry.raw;
  }
  output->warning=population->warning;
  // Cache reference-local placements, but run Effectors in generator space so
  // their axes and Field sampling do not rotate with the reference.
  std::span<const AffineTransform> placements=population->transforms;
  if(area_frame) {
    entry.framed.resize(placements.size());
    for(std::size_t i=0;i<placements.size();++i)entry.framed[i]=compose(*area_frame,placements[i]);
    placements=entry.framed;
  }
  AffineTransform shifted;shifted.tx=-origin.x;shifted.ty=-origin.y;
  const auto* generator=document.find_point_generator(id);
  const std::span<const ComponentResourceIntent> components=generator
      ? std::span<const ComponentResourceIntent>(generator->cloner_components) : std::span<const ComponentResourceIntent>{};
  auto layout = population->layout;
  if (layout && area_frame) { auto framed = std::make_shared<DistributionLayout>(*layout); framed->set_frame(compose(*area_frame, layout->frame)); layout = std::move(framed); }
  GeneratorEffectorContext context{source->effectors,components,0,{},{},population->attributes,id,{},layout};
  context.depths = population->depths;
  const auto affected=evaluate_generator_effectors(eval, document,context,
      compose(shifted,*inv),placements,population->random_indices,1,probe,time_seconds,audio);
  if(affected.warning)output->warning=affected.warning;
  output->points=population->attributes;
  std::size_t written=0;
  PointCloudPoint decomposition;bool decomposed=false;
  for(const auto& occurrence:affected.occurrences) {
    auto& p=output->points[occurrence.occurrence_index];const auto& m=occurrence.transform;
    const std::array linear{m.a,m.b,m.c,m.d};
    if(!decomposed||decomposition.linear!=linear){set_point_matrix(decomposition,m);decomposed=true;}
    p.position={m.tx,m.ty};p.rotation=decomposition.rotation;p.scale=decomposition.scale;p.linear=linear;
    p.position.x+=origin.x;p.position.y+=origin.y;
    p.opacity=occurrence.opacity;p.value=occurrence.value;p.color=occurrence.color;
    p.hue=occurrence.hue;p.saturation=occurrence.saturation;p.lightness=occurrence.lightness;
    p.depth=occurrence.depth;
    const Rect bounds{p.position.x-.5,p.position.y-.5,1,1};
    output->bounds=output->bounds?united(*output->bounds,bounds):bounds;
    if(written!=occurrence.occurrence_index)output->points[written]=std::move(p);
    ++written;
  }
  output->points.resize(written);
  apply_point_source_grid_snap(eval, document, id, *world, *output);
  return output;
}
bool point_source_depends_on(const Document& document,const Uuid& owner,std::span<const Uuid> changed,std::optional<Uuid> input_parent) {
  std::unordered_set<Uuid> visited;
  const auto directly_changed=[&](const Uuid& node) {
    std::optional<Uuid> cursor=node;
    while(cursor) {
      if(input_parent&&*cursor==*input_parent&&*cursor!=node)break;
      if(std::ranges::find(changed,*cursor)!=changed.end())return true;
      cursor=document.parent_of(*cursor);
    }
    return false;
  };
  std::function<bool(const Uuid&)> depends=[&](const Uuid& node) {
    if(!visited.insert(node).second)return false;
    if(directly_changed(node))return true;
    // Retained reference keys reserve dependencies even when their track is disabled.
    for(const auto& track:document.composed_read_animation_tracks())if(track.owner==node&&track.value_type==AnimationValueType::optional_reference)
      for(const auto& key:track.keys)if(const auto* id=std::get_if<std::string>(&key.value);id&&!id->empty()&&depends(Uuid{*id}))return true;
    const auto ref=[&](const std::optional<Uuid>& id){return id && depends(*id);};
    if(const auto* g=document.find_point_generator(node);g && ref(point_generation_reference(*g)))return true;
    if(const auto* p=document.point_source(node))for(const auto& a:p->effectors)if(depends(a.effector_id))return true;
    if(document.point_source(node))
      for(const auto* modifier:point_source_grid_modifiers(document,node))
        if(depends(modifier->id))return true;
    if(const auto* e=document.find_effector(node)) {
      if(ref(e->target_node_id)||ref(e->spline_path_id))return true;
      for(const auto& a:e->fields)if(depends(a.field_id))return true;
    }
    if(const auto* f=document.find_field(node);f && (ref(f->path_reference)||ref(f->point_reference)||ref(f->image_reference)||
        (f->kind==FieldKind::selection_set&&std::ranges::any_of(
            input_matched_sets(document,f->input,document_selection_sets(document)),
            [&](const auto& set){return depends(set.owner);}))))return true;
    if(const auto* b=document.find_bend(node)) {
      if(ref(b->spline)||ref(b->rail)||ref(b->slice_extend.cutters)||ref(b->fit_curve.boundary))return true;
      for(const auto& a:b->field_assignments)if(depends(a.field_id))return true;
    }
    if(const auto* g=document.find_generate_modifier(node)) {
      if(ref(g->circle_packing.target))return true;
      if(ref(g->puzzle.outline_shape)||ref(g->puzzle.cut_lines)||ref(g->puzzle.tab_profile))return true;
      if(ref(g->cloner_path_reference)||ref(g->cloner_area_reference)||ref(g->cloner_point_cloud_reference))return true;
      for(const auto& a:g->cloner_effectors)if(depends(a.effector_id))return true;
      for(const auto& a:g->field_assignments)if(depends(a.field_id))return true;
    }
    if(const auto* t=document.find_text(node))for(const auto& a:t->effectors)if(depends(a.effector_id))return true;
    if(const auto* instance=document.find_instance(node);instance && depends(instance->source))return true;
    if(const auto* children=document.children_of(node))for(const auto& child:*children)if(depends(child))return true;
    return false;
  };
  return depends(owner);
}
}
