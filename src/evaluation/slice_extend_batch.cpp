#include "slice_extend_batch.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "../modifiers/slice_extend_contact.hpp"
#include <map>

namespace vecto::core {
namespace {
using namespace slice_detail;
struct Body {
  std::vector<std::size_t> items;
  Point center{}, direction{}, shift{};
  bool pinned{};
};
Uuid body_owner(const Document& doc,const BendIntent& bend,const DrawItem& item) {
  auto id=item.source.empty() ? item.owner : item.source;
  const auto scope=bend.children.empty() ? bend.parent : std::optional{bend.id};
  while (const auto parent=doc.parent_of(id)) {
    if (parent==scope || *parent==bend.id) break;
    id=*parent;
  }
  return id;
}
} // namespace
SliceExtendBatch prepare_slice_extend_batch(const Document& doc,const BendIntent& bend,
    const std::vector<DrawItem>& items,AffineTransform to_modifier,
    const BendEvaluationContext& context,const FieldStackSampler& sampler) {
  SliceExtendBatch result; result.shifts.resize(items.size());
  std::vector<MovingShape> shapes;
  std::vector<Body> bodies;
  std::map<std::string,std::size_t> body_indices;
  std::size_t vertices{};
  double maximum_motion{};
  const Point whole_input=deformer_input_center(items,to_modifier);
  for (std::size_t i=0;i<items.size();++i) {
    const auto& item=items[i]; auto local=context;
    bind_deformer_fields(local,bend,sampler,field_sample_index(item,i,items.size()),item.instance_selections,whole_input);
    const auto input=transform_canonical_path(item.path,compose(to_modifier,item.world_matrix));
    bool guide=false;
    for (auto id=std::optional{item.source.empty() ? item.owner : item.source};id;id=doc.parent_of(*id))
      if (id==bend.slice_extend.cutters) { guide=true; break; }
    if (guide) {
      auto plan=std::make_shared<SliceExtendPlan>(); plan->input=plan->rest=plan->target=input;
      result.plans.push_back(std::move(plan)); shapes.push_back({}); continue;
    }
    const auto plan=prepare_slice_extend_path(input,bend,local); result.plans.push_back(plan);
    if (plan->warning) result.warning=plan->warning;
    if (!input) { shapes.push_back({}); continue; }
    double radius=item.stroke ? item.stroke->width*.5 : 0;
    for (const auto& entry:item.appearance_program)
      if (entry.kind==AppearanceEntryKind::stroke) radius=std::max(radius,entry.stroke_width*.5);
    for (const auto& style:item.style_program) for (const auto& entry:style.entries)
      if (entry.kind==AppearanceEntryKind::stroke) radius=std::max(radius,entry.stroke_width*.5);
    const auto relative=compose(to_modifier,item.world_matrix);
    const double sum=relative.a*relative.a+relative.b*relative.b+relative.c*relative.c+relative.d*relative.d;
    const double determinant=relative.a*relative.d-relative.b*relative.c;
    radius*=std::sqrt(.5*(sum+std::sqrt(std::max(0.0,sum*sum-4*determinant*determinant))));
    auto shape=moving_shape(*plan,item.role==DrawRole::fill,radius);
    for (const auto& contour:shape.contours) {
      vertices+=contour.points.size();
      for (const auto& p:contour.points) maximum_motion=std::max(maximum_motion,length(p.delta));
    }
    if (shape.contours.empty() && !input->elements.empty()) result.warning="Slice Extend collision sampling budget exceeded";
    shapes.push_back(std::move(shape));
    const auto owner=body_owner(doc,bend,item);
    const std::string key=owner.text()+(item.generated_instance ? "/"+std::to_string(item.member_index) : "");
    const auto [found,inserted]=body_indices.emplace(key,bodies.size());
    if (inserted) bodies.push_back({{}, {}, {}, {}, doc.effective_lock(owner,LockScope::transform)});
    auto& body=bodies[found->second]; body.items.push_back(i);
    const auto bounds=input->bounds;
    body.center=add(body.center,{bounds.x+bounds.width*.5,bounds.y+bounds.height*.5});
    body.direction=add(body.direction,plan->push_direction);
  }
  if (bend.slice_extend.overlap==SliceOverlap::allow || maximum_motion<1e-10) return result;
  if (bodies.size()>256 || vertices>16384 || result.warning) {
    result.fraction=0;
    if (!result.warning) result.warning="Slice Extend overlap solver budget exceeded; source retained";
    return result;
  }
  for (auto& body:bodies) { body.center=mul(body.center,1.0/double(body.items.size())); body.direction=unit(body.direction); }
  const double horizon=1+std::min(1.0,bend.slice_extend.soft_limit/maximum_motion);
  double contact=horizon;
  for (const auto& shape:shapes) contact=std::min(contact,first_contact(shape,shape,contact,true));
  const auto distance=[&](const Body& a,const Body& b,double t,Point sa={},Point sb={}) {
    double value=std::numeric_limits<double>::infinity();
    for (const auto i:a.items) for (const auto j:b.items)
      value=std::min(value,clearance(shapes[i],shapes[j],t,sa,sb));
    return value;
  };
  std::vector<std::vector<double>> gaps(bodies.size(),std::vector<double>(bodies.size()));
  for (std::size_t a=0;a<bodies.size();++a) for (std::size_t b=a+1;b<bodies.size();++b)
    gaps[a][b]=distance(bodies[a],bodies[b],0);
  const auto inter_contact=[&](double limit) {
    for (std::size_t a=0;a<bodies.size();++a) for (std::size_t b=a+1;b<bodies.size();++b) {
      const double initial=gaps[a][b];
      if (initial<1e-6) continue; // Existing authored overlaps are preserved.
      for (const auto i:bodies[a].items) for (const auto j:bodies[b].items)
        limit=std::min(limit,first_contact(shapes[i],shapes[j],limit));
      const double gap=std::min(bend.slice_extend.minimum_gap,initial*.999);
      double radius{};
      for (const auto i:bodies[a].items) for (const auto j:bodies[b].items)
        radius=std::max(radius,shapes[i].radius+shapes[j].radius);
      if (gap+radius<=1e-9) continue;
      // Conservative advancement: distance cannot close faster than the sum of
      // the two maximum vertex speeds. This also respects positive clearance.
      double t{};
      for (unsigned step=0;step<128 && t<limit;++step) {
        const double remaining=distance(bodies[a],bodies[b],t)-gap;
        if (remaining<1e-5) { limit=std::min(limit,t); break; }
        const double next=t+remaining/(2*maximum_motion);
        if (next>=limit) break;
        if (step==127) limit=std::min(limit,t);
        t=next;
      }
    }
    return limit;
  };
  const auto limited_fraction=[&](double stop) {
    if (stop>=horizon-1e-10) return 1.0;
    stop=std::max(0.0,stop-.025/maximum_motion);
    const double width=std::min(stop,bend.slice_extend.soft_limit/maximum_motion);
    if (width>1e-10 && 1>stop-width)
      return std::clamp(stop-width*std::exp(-(1-stop+width)/width),0.0,1.0);
    return std::clamp(stop,0.0,1.0);
  };
  if (bend.slice_extend.overlap==SliceOverlap::limit) {
    result.fraction=limited_fraction(inter_contact(contact)); return result;
  }
  result.fraction=limited_fraction(contact);
  bool solved=false;
  for (std::size_t iteration=0;iteration<std::max<std::size_t>(1,bodies.size()*4);++iteration) {
    bool changed=false,blocked=false;
    for (std::size_t a=0;a<bodies.size();++a) for (std::size_t b=a+1;b<bodies.size();++b) {
      if (gaps[a][b]<1e-6) continue;
      auto& first=bodies[a]; auto& second=bodies[b];
      const double gap=std::min(gaps[a][b],bend.slice_extend.minimum_gap)+.025;
      if (distance(first,second,result.fraction,first.shift,second.shift)>=gap) continue;
      auto direction=unit(add(first.direction,second.direction));
      if (length(direction)<.5) direction=unit(sub(second.center,first.center));
      auto* upstream=&first; auto* downstream=&second;
      if (dot(sub(second.center,first.center),direction)<0) std::swap(upstream,downstream);
      if (downstream->pinned) { std::swap(upstream,downstream); direction=mul(direction,-1); }
      if (downstream->pinned || length(direction)<.5) { blocked=true; break; }
      const auto origin=downstream->shift;
      const auto free=[&](double amount) {
        return distance(*upstream,*downstream,result.fraction,upstream->shift,add(origin,mul(direction,amount)))>=gap;
      };
      double low{}, high=.25;
      while (high<1e7 && !free(high)) { low=high; high*=2; }
      if (high>=1e7) { blocked=true; break; }
      for (unsigned step=0;step<24;++step) {
        const double middle=(low+high)*.5;
        if (free(middle)) high=middle; else low=middle;
      }
      downstream->shift=add(origin,mul(direction,high)); downstream->direction=direction; changed=true;
    }
    if (blocked) break;
    if (!changed) { solved=true; break; }
  }
  if (!solved) {
    result.fraction=limited_fraction(inter_contact(contact));
    result.warning="Push Apart reached a fixed or conflicting arrangement; extension limited";
    return result;
  }
  for (const auto& body:bodies) for (const auto item:body.items) result.shifts[item]=body.shift;
  return result;
}
void apply_slice_extend_push(DrawItem& item,Point shift,AffineTransform world) {
  if (shift==Point{}) return;
  const auto delta=Point{world.a*shift.x+world.c*shift.y,world.b*shift.x+world.d*shift.y};
  item.world_matrix.tx+=delta.x; item.world_matrix.ty+=delta.y;
  item.transform=decompose(item.world_matrix).value_or(TransformIntent{});
  item.transformed_bounds=transformed_bounds(item.local_bounds,item.world_matrix);
  update_appearance_visual_bounds(item);
}
} // namespace vecto::core
