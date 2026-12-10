#include "material_field_map.hpp"
#include "effect_field_raster.hpp"
#include "fx_pass_fields.hpp"
#include "effector_field_evaluator.hpp"
#include "vecto/core/effect_fields.hpp"
#include <algorithm>
#include <cmath>
namespace vecto::core {
std::shared_ptr<const MaterialFieldMap> MaterialFieldMapCache::sample(const EvalContext& eval,const Document& doc,const SurfaceMaterialTag& tag,Rect bounds) {
  const auto prefix="surface_material_tag."+tag.id.text()+".mapping.";
  const auto properties=std::make_shared<const std::array<std::string,5>>(std::array{prefix+"offset_u",prefix+"offset_v",prefix+"rotation",prefix+"scale_u",prefix+"scale_v"});
  // A Field drives the Mapping row it is assigned to, like every other Field target: it is sampled
  // at the authored value (offset/rotation neutral 0, scale neutral 1).
  const auto& mapping=tag.mapping;
  const std::array targets{EffectFieldTarget{(*properties)[0],"Position U",mapping.offset[0],-1000000,1000000,0},
      EffectFieldTarget{(*properties)[1],"Position V",mapping.offset[1],-1000000,1000000,0},
      EffectFieldTarget{(*properties)[2],"Rotation",mapping.rotation,-1000000,1000000,0},
      EffectFieldTarget{(*properties)[3],"Scale U",mapping.scale[0],-1000000,1000000,1},
      EffectFieldTarget{(*properties)[4],"Scale V",mapping.scale[1],-1000000,1000000,1}};
  auto layers=tag.fields;
  std::erase_if(layers,[&](const auto& layer) {return std::ranges::none_of(targets,[&](const auto& target) {return field_assignment_affects(layer,target.property);});});
  if(layers.empty() || bounds.empty())return {};
  std::array<bool,5> active{};
  for(unsigned i=0;i<5;++i)active[i]=std::ranges::any_of(layers,[&](const auto& layer){return layer.enabled && field_assignment_affects(layer,targets[i].property);});
  if(!active[0] && !active[1] && !active[2] && !active[3] && !active[4])return {};
  EvaluatedEffect effect;effect.effect=tag.id;
  if(document_!=doc.id()) {cache_.clear();entries_.clear();bytes_=0;document_=doc.id();}
  auto key=EffectFieldMapCache::key(doc,effect,targets,layers,bounds,{},EvaluationQuality::interactive,false);
  // Cacheable sources are self-contained sampled intents. Their values and world
  // transforms are already in the key; unrelated timeline motion must not rebake.
  if(key) {key->targets[0].property="mapping.offset_u";key->targets[1].property="mapping.offset_v";key->targets[2].property="mapping.rotation";key->targets[3].property="mapping.scale_u";key->targets[4].property="mapping.scale_v";}
  if(key)if(const auto* found=cache_.find(*key))
    for(const auto& entry:entries_)if(entry.identity==found->front().pixels)return entry.map;
  auto source_document = std::make_shared<const Document>(doc);
  auto context = eval;
  context.gather_fields = true;
  if (context.sampled == &doc) context.sampled = source_document.get();
  auto sampler = std::make_shared<FieldStackSampler>(
      prepare_field_stack_sampler(context, *source_document, {}, layers, true));
  if(!*sampler)return {};
  for(const auto& target:targets)sampler->bind_vector_component(target.property,target.base);
  auto map=std::make_shared<MaterialFieldMap>();map->bounds=bounds;
  auto [width,height]=field_raster_size(*sampler,bounds,EvaluationQuality::interactive);
  map->width=std::min(width,512u);map->height=std::min(height,512u);
  std::array<EvaluatedEffect::ParameterMap,5> programs;
  bool gpu=std::ranges::none_of(layers,[&](const auto& layer) {const auto* source=doc.find_field(layer.field_id);return source && !spatial_effect_field(source->kind);});
  for(unsigned i=0;i<5;++i) {
    if(!active[i])continue;
    auto& raster=programs[i];const auto& target=targets[i];
    const auto range=sampler->value_bounds(target.base,target.property);
    raster.support_minimum=std::clamp(std::min({0.,target.base,range.first}),target.minimum,target.maximum);
    raster.support_maximum=std::clamp(std::max({0.,target.base,range.second}),target.minimum,target.maximum);
    if(!sample_field_program_map(*sampler,target,raster,bounds,EvaluationQuality::interactive,true,false)) {
      gpu=false;raster.minimum=raster.support_minimum;raster.maximum=raster.support_maximum;
    }
  }
  map->minimum=programs[0].minimum;map->maximum=programs[0].maximum;
  map->minimum_v=programs[1].minimum;map->maximum_v=programs[1].maximum;
  map->minimum_rotation=programs[2].minimum;map->maximum_rotation=programs[2].maximum;
  auto scale=std::make_shared<MaterialFieldMap>();scale->bounds=bounds;
  scale->minimum=programs[3].minimum;scale->maximum=programs[3].maximum;
  scale->minimum_v=programs[4].minimum;scale->maximum_v=programs[4].maximum;
  if(scale->minimum==scale->maximum && scale->minimum_v==scale->maximum_v && map->minimum==map->maximum && map->minimum_v==map->maximum_v && map->minimum_rotation==map->maximum_rotation)map->width=map->height=1;
  scale->width=map->width;scale->height=map->height;
  // Renderers add the decoded channel to the authored mapping (scale: multiply by 1 + delta).
  // An active channel holds the Field-driven value itself, so subtract (scale: divide by) the
  // authored value; an inactive channel stays a zero delta. A zero authored scale stays zero.
  for(unsigned i=0;i<3;++i)if(active[i]) {map->decode_a[i]=1;map->decode_b[i]=-targets[i].base;}
  for(unsigned i=0;i<2;++i)if(active[3+i]) {
    const double authored=targets[3+i].base;
    scale->decode_a[i]=std::abs(authored)>1e-12?1/authored:0;scale->decode_b[i]=std::abs(authored)>1e-12?-1.:0.;
  }
  if(gpu) {scale->program=programs[3].pass_program;scale->program_v=programs[4].pass_program;map->program=programs[0].pass_program;map->program_v=programs[1].pass_program;map->program_rotation=programs[2].pass_program;}
  // Selection sources retain document pointers, so keep their immutable snapshot alive.
  // CPU fallback shares the GPU encoding/domain but does no work on production GPU frames.
  map->reference_pixels=[source_document,sampler,properties,targets,active,bounds,width=map->width,height=map->height,
      ranges=std::array{std::pair{map->minimum,map->maximum},std::pair{map->minimum_v,map->maximum_v},std::pair{map->minimum_rotation,map->maximum_rotation},std::pair{scale->minimum,scale->maximum},std::pair{scale->minimum_v,scale->maximum_v}}](unsigned channel) {
    (void)source_document; // owns deferred selection sample sites, including scale callbacks
    (void)properties; // owns the deferred target address views
    auto pixels=std::make_shared<std::vector<float>>(std::size_t(width)*height,0.f);
    if(channel>=5 || !active[channel])return std::shared_ptr<const std::vector<float>>(pixels);
    const auto& target=targets[channel];const auto [low,high]=ranges[channel];
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x) {
      const Point point{bounds.x+(x+.5)*bounds.width/width,bounds.y+(y+.5)*bounds.height/height};
      const auto sample=sampler->evaluate(target.base,point,0,{},{},target.property);
      const auto value=std::clamp(masked_effect_field_value(target,sample.value,sample.mask_weight()),target.minimum,target.maximum);
      (*pixels)[std::size_t(y)*width+x]=high>low?float((value-low)/(high-low)):0.f;
    }
    return std::shared_ptr<const std::vector<float>>(pixels);
  };
  scale->reference_pixels=[sample=map->reference_pixels](unsigned channel) {
    return sample(channel<2?channel+3:5);
  };
  map->scale=scale;
  if(!gpu) {
    const auto u=map->cpu_pixels(),v=map->cpu_pixels(1),r=map->cpu_pixels(2);map->pixels=u;
    map->reference_pixels=[v,r](unsigned channel) {return channel==2?r:v;};
  }
  // Reserve all five possible CPU planes as well as program storage against the bounded cache.
  std::size_t bytes=std::size_t(map->width)*map->height*5*sizeof(float);
  const auto program_bytes=[&](auto&& self,const EvaluatedFieldPassProgram& p)->void {
    bytes+=sizeof(p)+p.layers.size()*sizeof(EvaluatedFieldPassProgram::Layer)+p.procedurals.size()*sizeof(EvaluatedFieldPassProgram::Procedural);
    bytes+=(p.luts.size()+p.iterations.size())*sizeof(float)+p.structure.size();
    for(const auto& operand:p.operands)if(operand)bytes+=operand->size()*sizeof(float);
    for(const auto& source:p.procedurals) {
      bytes+=source.noise.remap.size()*sizeof(source.noise.remap.front());
      for(const auto& parameter:source.parameters)self(self,*parameter.program);
    }
  };
  for(const auto& raster:programs)if(raster.pass_program)program_bytes(program_bytes,*raster.pass_program);
  constexpr std::size_t budget=32*1024*1024;
  if(bytes_+bytes>budget || entries_.size()>=128) {cache_.clear();entries_.clear();bytes_=0;}
  if(key && bytes<=budget) {
    EvaluatedEffect::ParameterMap identity;identity.pixels=std::make_shared<const std::vector<float>>();
    entries_.push_back({map,identity.pixels});cache_.store(std::move(*key),{std::move(identity)});bytes_+=bytes;
  }
  return map;
}
}
