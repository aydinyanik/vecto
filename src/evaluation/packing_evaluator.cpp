#include "packing_evaluator.hpp"
#include "vecto/core/image_field_source.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "packing_collision.hpp"
#include <bit>
#include <tuple>
#include <limits>
#include "effector_field_evaluator.hpp"
#include "generated_selection_evaluation.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <numeric>

namespace vecto::core {
namespace {
double random_value(std::uint32_t seed, std::uint32_t index, std::uint32_t channel) {
  auto h = seed ^ ((index + 1) * 0x9e3779b1u) ^ ((channel + 1) * 0x85ebca6bu);
  h = (h ^ (h >> 16)) * 0x21f0aaadu;
  h = (h ^ (h >> 15)) * 0x735a2d97u;
  return double(h ^ (h >> 15)) / 4294967296.0;
}
using namespace packing_detail;
struct Placement { std::uint32_t id; std::size_t source; Point anchor; double angle, scale; };
struct CacheEntry {
  std::vector<std::uint64_t> signature;
  std::vector<std::shared_ptr<const CanonicalPath>> paths;
  std::vector<std::shared_ptr<const std::vector<RingSet>>> shapes;
  std::map<std::tuple<std::size_t,double,int>,Sprite> sprites;
  std::size_t sprite_bytes{};
  std::vector<Placement> fixed;
  bool fixed_valid{};
};
// Exact lattice memoization is valid for spatial Fields, never index-random Fields.
struct FieldMemo {
  FieldStackSampler sample;
  int width; double cell, half_width, half_height;
  std::vector<double> values;
  double get(int x,int y,std::uint32_t index) {
    const Point point{x*cell-half_width,y*cell-half_height};
    if(values.empty())return sample(point,index);
    auto& result=values[std::size_t(y)*width+x];
    if(std::isnan(result))result=sample(point,index);
    return result;
  }
};
}
struct PackingCache {
  // At most four generator working sets; each sprite pool is capped at 8 MiB.
  std::map<std::string,CacheEntry> entries;
};
std::shared_ptr<PackingCache> make_packing_cache() { return std::make_shared<PackingCache>(); }

std::vector<DrawItem> evaluate_packing(const EvalContext& eval, const Document& document,
    const GenerateModifierIntent& generator, const Uuid& owner, AffineTransform world,
    const std::vector<DrawItem>& input,
    std::optional<EvaluationWarning>& warning, PackingCache* cache) {
  std::vector<DrawItem> output;
  const auto inv=inverse(world); const auto& p=generator.packing;
  if(!inv || !valid_packing_intent(p) || input.empty())return output;
  const auto assignments_for=[&](std::string_view target) {
    return field_layers_for_target(generator.field_assignments,target);
  };
  const auto scale_assignments=assignments_for("packing.scale");
  const auto mask_assignments=assignments_for("packing.mask");
  const bool has_scale=!scale_assignments.empty(),has_mask=!mask_assignments.empty();
  const auto prepare=[&](const std::vector<FieldAssignment>& assignments) -> FieldStackSampler {
    auto sampler=prepare_field_stack_sampler(eval, document,*inv,assignments);
    if(!sampler) {
      warning=EvaluationWarning{generator.id,"Packing Field is unavailable; influence is zero",false};
      return [](Point,std::uint32_t,SelectionSample,FieldSampleIndex){return 0.0;};
    }
    for(const auto& assignment:assignments) {
      const auto* field=document.find_field(assignment.field_id);
      if(field && (field->kind==FieldKind::image || field->kind==FieldKind::color_range || field->kind==FieldKind::depth_ai) &&
          (!field->image_reference || !is_image_field_source(document, *field->image_reference) ||
           (document.raster.find_image(*field->image_reference) && (!eval.images || !eval.images(*document.raster.find_image(*field->image_reference))))))
        warning=EvaluationWarning{generator.id,"Image Field is waiting for an Image, Paint Layer or Drawing Layer; influence is zero",false};
    }
    return [sampler=std::move(sampler), &generator](Point point, std::uint32_t index, SelectionSample, FieldSampleIndex) {
      return sampler(point,index,{nullptr,0,&generator.id,generator.cloner_components,index},
                     {index,static_cast<std::uint32_t>(generator.packing.count)});
    };
  };
  auto scale_field=prepare(scale_assignments),mask_field=prepare(mask_assignments);
  if (scale_field.layers) {
    auto sample=scale_field.layers;
    static_cast<FieldStackSampler::Base&>(scale_field)=[sample,&p](Point point,std::uint32_t index,SelectionSample selection,FieldSampleIndex member) {
      const auto result=sample(p.maximum_scale,point,index,selection,member,{});
      const double scale=p.minimum_scale+(result.value-p.minimum_scale)*result.mask_weight();
      return (scale-p.minimum_scale)/std::max(1e-9,p.maximum_scale-p.minimum_scale);
    };
  }
  if (mask_field.layers) {
    auto sample=mask_field.layers;
    static_cast<FieldStackSampler::Base&>(mask_field)=[sample](Point point,std::uint32_t index,SelectionSample selection,FieldSampleIndex member) {
      return sample(1,point,index,selection,member,{}).weighted();
    };
  }
  const double cell=std::max(p.width,p.height)/768.0;
  const int width=std::max(1,int(std::floor(p.width/cell))),height=std::max(1,int(std::floor(p.height/cell)));
  std::map<std::uint32_t,Source> sources;
  std::vector<std::uint64_t> signature;
  const auto number=[&](double value){signature.push_back(std::bit_cast<std::uint64_t>(value==0?0.0:value));};
  for(double value:{p.width,p.height,p.minimum_scale,p.maximum_scale,p.padding,p.rotation_min,
                    p.rotation_max,p.rotation_step,p.count,p.seed,double(p.fixed_layout),double(has_scale)})number(value);
  std::size_t retained_bytes=0;
  for(const auto& item:input) {
    auto& source=sources[item.instance_source_index];
    const auto local=transformed_bounds(item.visual_bounds,*inv);
    source.bounds=source.items.empty()?local:united(source.bounds,local);source.items.push_back(&item);
    const auto relative=compose(*inv,item.world_matrix);
    signature.push_back(item.instance_source_index);
    const auto shape=item.path?path_fingerprint(*item.path):ContentFingerprint{};
    signature.push_back(shape.low);signature.push_back(shape.high);
    for(double value:{relative.a,relative.b,relative.c,relative.d,relative.tx,relative.ty,
                      local.x,local.y,local.width,local.height})number(value);
    signature.push_back(!item.image_key.empty() || item.stroke.has_value() || !item.appearance_layers.empty() ||
        std::ranges::any_of(item.appearance_program,[](const auto& x){return x.kind==AppearanceEntryKind::stroke;}) ||
        std::ranges::any_of(item.style_program,[](const auto& x){return !x.effects.empty();}));
    if(item.path)retained_bytes+=sizeof(CanonicalPath)+item.path->elements.capacity()*sizeof(PathElement)+
        item.path->cubic_sources.capacity()*sizeof(CubicSourceSpan);
  }
  CacheEntry temporary;
  CacheEntry* workspace=&temporary;
  const bool retain=cache && retained_bytes<8*1024*1024 && input.size()<=2048;
  if(retain) {
    if(!cache->entries.contains(generator.id.text()) && cache->entries.size()>=4)cache->entries.erase(cache->entries.begin());
    workspace=&cache->entries[generator.id.text()];
  }
  auto& work=*workspace;
  const bool geometry_reused=work.signature==signature;
  if(!geometry_reused) {
    work={};work.signature=std::move(signature);
    for(const auto& item:input)work.paths.push_back(item.path);
  }
  std::vector<Source*> choices;
  std::size_t shape_bytes=0;
  for(auto& [id,source]:sources) {
    (void)id;
    if(source.bounds.width<=0 || source.bounds.height<=0)continue;
    AffineTransform center;center.tx=-source.bounds.x-source.bounds.width/2;center.ty=-source.bounds.y-source.bounds.height/2;
    if(!geometry_reused) {
      auto shapes=std::make_shared<std::vector<RingSet>>();
      if(!p.fixed_layout)for(const auto* item:source.items)shapes->push_back(flatten(*item,compose(center,*inv),cell));
      work.shapes.push_back(shapes);
    }
    source.shapes=work.shapes[choices.size()];
    for(const auto& shape:*source.shapes)for(const auto& ring:shape.rings)shape_bytes+=ring.capacity()*sizeof(Point);
    source.bounds={-source.bounds.width/2,-source.bounds.height/2,source.bounds.width,source.bounds.height};
    choices.push_back(&source);
  }
  if(choices.empty())return output;
  std::vector<Placement> placements;
  if(p.fixed_layout && work.fixed_valid)placements=work.fixed;
  else {
    const auto memo=[&](FieldStackSampler sample,const std::vector<FieldAssignment>& assignments) {
      const bool spatial=std::ranges::none_of(assignments,[&](const auto& assignment){
        const auto* f=document.find_field(assignment.field_id);return f&&f->enabled&&
            (f->kind==FieldKind::random||f->kind==FieldKind::selection_set||f->kind==FieldKind::index||f->kind==FieldKind::time||f->kind==FieldKind::sound);
      });
      FieldMemo result{std::move(sample),width,cell,p.width/2,p.height/2,{}};
      if(spatial && !assignments.empty() && !p.fixed_layout)
        result.values.assign(std::size_t(width)*height,std::numeric_limits<double>::quiet_NaN());
      return result;
    };
    auto scale_memo=memo(scale_field,scale_assignments),mask_memo=memo(mask_field,mask_assignments);
    const bool same_fields=scale_assignments==mask_assignments && !scale_field.has_values;
    const auto mask_at=[&](int x,int y,std::uint32_t id){return same_fields?scale_memo.get(x,y,id):mask_memo.get(x,y,id);};
    OccupancyBoard board(std::size_t(width)*height);
    struct Member {std::uint32_t id;std::size_t source;double maximum,angle;};
    std::vector<Member> members;const auto seed=static_cast<std::uint32_t>(p.seed);
    for(std::uint32_t i=0;i<static_cast<std::uint32_t>(p.count);++i) {
      const auto source=std::min(std::size_t(random_value(seed,i,0)*choices.size()),choices.size()-1);
      const double size=has_scale?p.maximum_scale:std::lerp(p.minimum_scale,p.maximum_scale,std::pow(random_value(seed,i,1),2.0));
      const double range=p.rotation_max-p.rotation_min;
      const double angle=p.rotation_step>0?p.rotation_min+
          std::floor(random_value(seed,i,2)*(std::floor(range/p.rotation_step)+1))*p.rotation_step:
          std::lerp(p.rotation_min,p.rotation_max,random_value(seed,i,2));
      members.push_back({i,source,size,angle});
    }
    std::stable_sort(members.begin(),members.end(),[&](const auto& a,const auto& b){
      const auto& x=choices[a.source]->bounds;const auto& y=choices[b.source]->bounds;
      return x.width*x.height*a.maximum*a.maximum>y.width*y.height*b.maximum*b.maximum;
    });
    std::size_t attempts=0,scan_work=0;
    constexpr std::size_t max_scan_work=40'000'000,max_sprite_bytes=8*1024*1024;
    // Spiral trigonometry is shared by every source and occurrence.
    std::array<Point,128> spiral{};
    for(unsigned i=0;i<spiral.size();++i) {
      const double t=i*.47,radius=std::sqrt(double(i)/128.0)*.5;
      spiral[i]={std::cos(t)*radius,std::sin(t)*radius};
    }
    for(const auto& member:members) {
      const auto& source=*choices[member.source];
      std::array<const Sprite*,33> member_sprites{};
      for(unsigned attempt=0;attempt<512 && attempts<100000 && scan_work<max_scan_work;++attempt,++attempts) {
        const auto offset=spiral[attempt%128];
        const double cx=.15+(random_value(seed,member.id,3+attempt/128)-.5)*.3;
        const double cy=.15+(random_value(seed,member.id,9+attempt/128)-.5)*.3;
        const int px=int(width*(.35+cx+offset.x)),py=int(height*(.35+cy+offset.y));
        if(px<0||px>=width||py<0||py>=height)continue;
        const Point anchor{px*cell-p.width/2,py*cell-p.height/2};
        if(!p.fixed_layout && has_mask && mask_at(px,py,member.id)<=.01)continue;
        const double desired=p.fixed_layout?p.maximum_scale:has_scale?
            std::lerp(p.minimum_scale,p.maximum_scale,std::clamp(scale_memo.get(px,py,member.id),0.0,1.0)):member.maximum;
        const int band=p.fixed_layout?32:std::clamp(int(std::floor(32*(desired-p.minimum_scale)/
            std::max(1e-9,p.maximum_scale-p.minimum_scale))),0,32);
        const double scale=std::lerp(p.minimum_scale,p.maximum_scale,band/32.0);
        if(!member_sprites[band]) {
          const auto key=std::tuple{member.source,member.angle,band};
          auto found=work.sprites.find(key);
          if(found==work.sprites.end()) {
            TransformIntent tr;tr.rotation=member.angle;tr.scale={scale,scale};
            auto sprite=rasterize(source,affine_from(tr),cell,p.padding,p.fixed_layout);
            const auto bytes=sizeof(Sprite)+sprite.spans.capacity()*sizeof(Span)+64;
            if(work.sprite_bytes+bytes>max_sprite_bytes) {
              work.sprites.clear();work.sprite_bytes=0;member_sprites.fill(nullptr);
            }
            work.sprite_bytes+=bytes;found=work.sprites.emplace(key,std::move(sprite)).first;
          }
          member_sprites[band]=&found->second;
        }
        const auto& sprite=*member_sprites[band];
        if(sprite.spans.empty() || px+sprite.left<0||py+sprite.top<0||px+sprite.right>=width||py+sprite.bottom>=height)continue;
        bool collision=false;
        for(const auto& span:sprite.spans) {
          const auto start=std::size_t(py+span.y)*width+px+span.left;
          const auto length=span.right-span.left+1;scan_work+=length;
          if(scan_work>=max_scan_work || board.overlaps(start,length)){collision=true;break;}
          if(!p.fixed_layout && has_mask) {
            for(int x:{span.left,(span.left+span.right)/2,span.right})
              if(mask_at(px+x,py+span.y,member.id)<=.01){collision=true;break;}
            if(collision)break;
          }
        }
        if(collision)continue;
        for(const auto& span:sprite.spans) {
          const auto start=std::size_t(py+span.y)*width+px+span.left;
          board.occupy(start,span.right-span.left+1);
        }
        placements.push_back({member.id,member.source,anchor,member.angle,p.fixed_layout?member.maximum:scale});break;
      }
    }
    if(p.fixed_layout){work.fixed=placements;work.fixed_valid=true;}
  }
  for(const auto& placed:placements) {
    const auto& source=*choices[placed.source];
    const double scale=p.fixed_layout && has_scale?std::lerp(p.minimum_scale,p.maximum_scale,
        std::clamp(scale_field(placed.anchor,placed.id),0.0,1.0)):placed.scale;
    const double mask=has_mask?std::clamp(mask_field(placed.anchor,placed.id),0.0,1.0):1.0;
    TransformIntent tr;tr.position=placed.anchor;tr.rotation=placed.angle;tr.scale={scale,scale};
    const auto placement=affine_from(tr);
      Rect original{}; bool first=true;
      for(const auto* item:source.items) {
        const auto b=transformed_bounds(item->visual_bounds,*inv);
        original=first?b:united(original,b);first=false;
      }
      AffineTransform center;center.tx=-original.x-original.width/2;center.ty=-original.y-original.height/2;
      for(const auto* input_item:source.items) {
        auto item=*input_item;
        const auto delta=compose(world,compose(placement,compose(center,*inv)));
        item.world_matrix=compose(delta,item.world_matrix);
        for(auto& scope:item.composite_scopes) if(scope.clip || scope.shape_clip) {
          scope.clip_to_world=compose(delta,scope.clip_to_world);
          scope.object=Uuid{scope.object.text()+"/"+generator.id.text()+"/"+std::to_string(placed.id)};
        }
        item.transform=decompose(item.world_matrix).value_or(TransformIntent{});
        if(item.source.text().empty()) item.source=item.owner;
        item.owner=owner;item.generated_instance=true;item.instance_index=placed.id;
        select_generated_member(item,generator,placed.id);
        item.instance_source_index=static_cast<std::uint32_t>(placed.source);
        EffectorOccurrence appearance;appearance.opacity=mask;
        if (!item.image_key.empty()) {
          // Disposable scope identity must distinguish occurrences with different mask values.
          const Uuid scope{generator.id.text() + "/packing/" + std::to_string(placed.id)};
          item.composite_scopes.push_back({scope,mask,BlendMode::normal});
        }
        else apply_effector_appearance(item,appearance);
        item.transformed_bounds=transformed_bounds(item.local_bounds,item.world_matrix);
        item.visual_bounds=padded(item.transformed_bounds,1.0);
        if(item.appearance_resolved) update_appearance_visual_bounds(item);
        output.push_back(std::move(item));
      }
  }
  // Underfill follows from the inputs; it replaces an earlier warning without hiding that one's kind.
  if(placements.size()<static_cast<std::size_t>(p.count))warning=EvaluationWarning{generator.id,
      "Packing placed "+std::to_string(placements.size())+" of "+std::to_string(int(p.count))+
      " objects. Increase the region or reduce size/spacing/count.",false,!warning||warning->deterministic};
  std::stable_sort(output.begin(),output.end(),[](const auto& a,const auto& b){return a.instance_index<b.instance_index;});
  if(retain && shape_bytes+retained_bytes>8*1024*1024)cache->entries.erase(generator.id.text());
  return output;
}
} // namespace vecto::core
