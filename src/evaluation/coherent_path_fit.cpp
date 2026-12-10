#include "coherent_path_fit.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/geometry/cubic_interpolation.hpp"

#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <stdexcept>

namespace vecto::core {
namespace {
Point mix(Point a,Point b,double t) {return {std::lerp(a.x,b.x,t),std::lerp(a.y,b.y,t)};}
Point at(const ShapeCubic& p,double t) {
  return mix(mix(mix(p[0],p[1],t),mix(p[1],p[2],t),t),
      mix(mix(p[1],p[2],t),mix(p[2],p[3],t),t),t);
}
double distance(Point a,Point b,const AffineTransform& m) {
  const auto x=a.x-b.x,y=a.y-b.y;return std::hypot(m.a*x+m.c*y,m.b*x+m.d*y);
}
ShapeCubic line(Point a,Point b) {return {a,mix(a,b,1./3),mix(a,b,2./3),b};}
double turning(const std::array<Point,17>& points) {
  double total{};std::optional<Point> previous;
  for(std::size_t i=1;i<points.size();++i) {
    const Point d{points[i].x-points[i-1].x,points[i].y-points[i-1].y};
    if(d.x==0 && d.y==0)continue;
    if(previous)total+=std::abs(std::atan2(previous->x*d.y-previous->y*d.x,previous->x*d.x+previous->y*d.y));
    previous=d;
  }
  return total;
}
}  // namespace
void CoherentFitBudget::check() const {
  if(stop.stop_requested())throw std::runtime_error("Coherent deformation fitting was cancelled");
}
std::unordered_set<Uuid> rig_route_owners(const Document& document,const BendIntent& binding) {
  std::unordered_set<Uuid> owners;
  for(const auto& bone:binding.rig_binding.route)
    for(auto node=std::optional{bone.bone};node && owners.insert(*node).second;node=document.parent_of(*node)) {}
  return owners;
}
void prepare_rig_sampler(DeformerSampler& sampler,const BendIntent& binding) {
  for(const auto& bone:binding.rig_binding.route)sampler.rig_route.push_back(bone.bone);
  sampler.rig_owners=rig_route_owners(sampler.budget.document,binding);
}
const BendIntent& DeformerSampler::at(double frame) {
  if(const auto found=cache.find(frame);found!=cache.end())return found->second;
  budget.check();
  if(cache.size()>=65536)throw std::runtime_error("Animated deformation exceeds 65,536 sampled deformer states; shorten the range.");
  const auto samples=sample_animation_frame(budget.document,frame,true,nullptr,[&](const Uuid& owner){return owner==id;});
  apply_animation_samples(scratch,samples,++revision,{id});
  const auto* intent=scratch.find_bend(id);
  if(!intent)throw std::runtime_error("Animated deformer is unavailable.");
  // Mirror the evaluator's passthrough rules instead of inventing a mapping.
  if(!deformer_has_material_point_map(*intent))
    throw std::runtime_error("Animated deformer mode has no point map; "+std::string(deformer_material_mapping_reason(*intent))+'.');
  if(intent->kind!=DeformerKind::rig_binding &&
      (!(intent->width>0) || !(intent->height>0) || !std::isfinite(intent->width) || !std::isfinite(intent->height)))
    throw std::runtime_error("Animated deformer cage has zero or non-finite extent.");
  if(intent->kind==DeformerKind::bend && intent->mode==BendMode::limited && intent->start==intent->end)
    throw std::runtime_error("Animated Bend limits coincide, which passes geometry through.");
  // Orient follows the flattened guide's per-sample normals, which jump between
  // samples; a fixed-topology path cannot meet the tolerance across those breaks.
  if(intent->kind==DeformerKind::spline && intent->spline_orient)
    throw std::runtime_error("Animated Spline deformation with Orient follows discontinuous guide normals; turn off Orient to export it.");
  return cache.emplace(frame,*intent).first->second;
}
const std::shared_ptr<const RigBindingPlan>& DeformerSampler::rig_plan(double frame) {
  if(const auto found=rig_plans.find(frame);found!=rig_plans.end())return found->second;
  const auto& intent=at(frame);
  if(!rig_scratch)rig_scratch.emplace(budget.document);
  auto& posed=*rig_scratch;
  const auto samples=sample_animation_frame(budget.document,frame,true,nullptr,[&](const Uuid& owner){return rig_owners.contains(owner);});
  apply_animation_samples(posed,samples,++revision,std::vector<Uuid>(rig_owners.begin(),rig_owners.end()));
  EvalContext fields;fields.authored=&budget.document;fields.sampled=&posed;fields.frame=frame;
  std::vector<Uuid> changed;
  (void)solve_object_constraints(posed,fields,{},changed,{.owners=std::span<const Uuid>(rig_route)});
  const auto world=posed.world_matrix(id);const auto back=world?inverse(*world):std::nullopt;
  if(!back)throw std::runtime_error("Rig Binding has a singular transform.");
  std::string problem;
  auto result=prepare_rig_binding(intent.rig_binding,pose_rig_binding_route(posed,rig_route,*back,intent.rig_binding.method),problem);
  if(!result)throw std::runtime_error(problem.empty()?"Rig Binding could not be posed.":problem);
  return rig_plans.emplace(frame,std::move(result)).first->second;
}
PathFit::PathFit(CoherentFitBudget& b,std::vector<DeformerLink> links,const CanonicalPath& path,AffineTransform pixels)
    :budget(b),chain(std::move(links)),to_pixels(pixels),current(chain.size()) {
  Point current_point{},start{};ShapeContour contour;
  const auto flush=[&] {
    if(contour.source.empty())throw std::runtime_error("Animated deformation requires nonempty source contours.");
    for(std::size_t i=0;i<contour.source.size();++i)contour.spans.push_back({i});
    segments+=contour.spans.size();contours.push_back(std::move(contour));contour={};
  };
  bool active{};
  for(const auto& e:path.elements) {
    budget.check();
    if(e.verb==PathVerb::move) {if(active)flush();current_point=start=e.points[0];active=true;continue;}
    if(!active)throw std::runtime_error("Animated deformation source has a segment without a contour.");
    if(e.verb==PathVerb::close) {
      if(current_point!=start)contour.source.push_back(line(current_point,start));
      contour.closed=true;flush();active=false;continue;
    }
    ShapeCubic c;
    if(e.verb==PathVerb::line)c=line(current_point,e.points[0]);
    else if(e.verb==PathVerb::quadratic)c={current_point,mix(current_point,e.points[0],2./3),mix(e.points[1],e.points[0],2./3),e.points[1]};
    else c={current_point,e.points[0],e.points[1],e.points[2]};
    contour.source.push_back(c);current_point=c[3];
  }
  if(active)flush();
  if(contours.empty() || segments>4096)throw std::runtime_error("Animated deformation exceeds the 4,096 corresponding-segment budget; simplify the source artwork.");
}
void PathFit::set_frame(double frame) {
  for(std::size_t i=0;i<chain.size();++i) {
    current[i]=&chain[i].sampler->at(frame);
    if(current[i]->kind!=DeformerKind::rig_binding)continue;
    const auto& plan=chain[i].sampler->rig_plan(frame);
    chain[i].context.rig_binding_plan=plan;
    chain[i].context.rig_binding_part=plan->part(chain[i].part);
    chain[i].context.puppet_plan=plan->mesh;
    chain[i].context.puppet_part=rig_mesh_part(*plan,chain[i].part);
  }
}
Point PathFit::mapped(Point p) {
  budget.check();
  if(++budget.geometry_samples>kCoherentFitGeometryLimit)throw std::runtime_error("Animated deformation exceeds 8,000,000 geometry probes; shorten the range or reduce source detail/frequency.");
  const auto map=[&](std::size_t i,Point point) {
    const auto& intent=*current[i];
    const auto result=map_deformer_point(point,intent,chain[i].scope.value_or(Rect{0,0,intent.width,intent.height}),chain[i].context);
    if(!result.point)throw std::runtime_error(result.diagnostic.value_or("Non-finite deformation sample."));
    return *result.point;
  };
  if(chain.size()==1)return map(0,p);
  // Stack order: earlier links deform first, each in its own host space.
  Point world=transform_point(chain.back().host,p);
  for(std::size_t i=0;i<chain.size();++i)world=transform_point(chain[i].host,map(i,transform_point(chain[i].back,world)));
  return transform_point(chain.back().back,world);
}
std::pair<ShapeCubic,double> PathFit::fit(const ShapeContour& contour,const ShapeSpan& span,double margin,bool light) {
  const auto& src=contour.source[span.segment];
  std::array<Point,17> source,actual;
  // Light checks map the interpolation quarters plus the midpoint probe.
  constexpr std::array<std::size_t,5> quick{0,4,8,12,16};
  const auto probe=[&](std::size_t i) {source[i]=at(src,std::lerp(span.start,span.end,i/16.));actual[i]=mapped(source[i]);};
  if(light)for(const auto i:quick)probe(i);
  else for(std::size_t i=0;i<source.size();++i)probe(i);
  const auto cubic=geometry::interpolate_cubic_quarters(actual[0],actual[4],actual[12],actual[16]);
  double error{};
  if(light) {
    return {cubic,distance(actual[8],at(cubic,.5),to_pixels)};
  }
  // Any deformer may add loops or waves between coincident probes, so a visible
  // span must not turn much further than its source, independent of deformer
  // kind. Genuine corners (for example a falloff boundary) keep their turning at
  // every scale; below a few output pixels the probe error alone governs them.
  double length{};
  for(std::size_t i=1;i<actual.size();++i)length+=distance(actual[i],actual[i-1],to_pixels);
  if(length>8*margin*budget.tolerance && turning(actual)-turning(source)>std::numbers::pi/4)
    return {cubic,std::numeric_limits<double>::infinity()};
  for(std::size_t i=1;i<16;++i)if(i!=4 && i!=12)error=std::max(error,distance(actual[i],at(cubic,i/16.),to_pixels));
  return {cubic,error};
}
void PathFit::presplit(double length) {
  if(!(length>0) || !std::isfinite(length))return;
  for(auto& contour:contours) {
    std::vector<ShapeSpan> spans;
    for(const auto& span:contour.spans) {
      budget.check();const auto& c=contour.source[span.segment];double polygon{};
      for(std::size_t i=1;i<4;++i)polygon+=std::hypot(c[i].x-c[i-1].x,c[i].y-c[i-1].y);
      const double pieces=std::ceil(polygon*(span.end-span.start)/length);
      if(segments+std::max(pieces,1.)-1>4096)
        throw std::runtime_error("Coherent deformation exhausted its 4,096 segment budget for this deformation frequency; reduce frequency or source detail.");
      const auto count=std::max<std::size_t>(1,std::size_t(pieces));segments+=count-1;
      for(std::size_t i=0;i<count;++i)
        spans.push_back({span.segment,std::lerp(span.start,span.end,double(i)/count),std::lerp(span.start,span.end,double(i+1)/count)});
    }
    contour.spans=std::move(spans);
  }
}
void PathFit::refine(double frame) {
  set_frame(frame);
  // Refine with half the acceptance thresholds. Without this hysteresis, spans
  // near a threshold at one probe time fail at the next and restart the fit.
  for(auto& contour:contours)for(std::size_t i=0;i<contour.spans.size();) {
    budget.check();const auto span=contour.spans[i];
    if(const auto error=fit(contour,span,.5).second;error<=budget.tolerance/4) {
      spatial_error=std::max(spatial_error,error);++i;continue;
    }
    const auto middle=(span.start+span.end)/2;
    if(++segments>4096 || middle==span.start || middle==span.end)
      throw std::runtime_error("Coherent deformation exhausted its 4,096 segment/parameter precision budget; reduce frequency or source detail.");
    contour.spans[i].end=middle;
    contour.spans.insert(contour.spans.begin()+static_cast<std::ptrdiff_t>(i+1),{span.segment,middle,span.end});
  }
}
std::vector<ShapeCubic> PathFit::sample(double frame) {
  set_frame(frame);
  std::vector<ShapeCubic> result;result.reserve(segments);
  for(const auto& contour:contours)for(const auto& span:contour.spans) {
    const auto [c,error]=fit(contour,span,1,true);
    if(error>budget.tolerance/2) {refine(frame);throw ShapeScheduleChanged{};}
    spatial_error=std::max(spatial_error,error);result.push_back(c);
  }
  return result;
}
double PathFit::error(const std::vector<ShapeCubic>& actual,const std::vector<ShapeCubic>& a,
    const std::vector<ShapeCubic>& b,double t) const {
  if(actual.size()!=a.size() || actual.size()!=b.size())throw std::runtime_error("Incompatible deformation correspondence; no morph was serialized.");
  // Convex hull bound on the difference of two corresponding cubics, not just
  // vertex error. This bounds the entire interpolated curve at each time probe.
  double result{};
  for(std::size_t i=0;i<actual.size();++i)for(std::size_t j=0;j<4;++j)
    result=std::max(result,distance(actual[i][j],mix(a[i][j],b[i][j],t),to_pixels));
  return result;
}
const std::vector<ShapeCubic>& TemporalFit::sample(double frame,bool baseline) {
path.budget.check();
  if(baseline)baseline_frames.insert(frame);
  if(const auto found=cache.find(frame);found!=cache.end())return found->second;
  if(++path.budget.probe_samples>kCoherentFitProbeLimit ||
      (cache.size()+1)*path.segments>262144)
    throw std::runtime_error("Coherent deformation exhausted its scalar-probe/16 MiB sample-cache budget; shorten the range or reduce detail.");
  const auto& cubics=cache.emplace(frame,path.sample(frame)).first->second;
  if(measure)sizes.emplace(frame,measure(cubics));
return cubics;
}
void TemporalFit::interval(double a,double b,const std::vector<ShapeCubic>& ca,const std::vector<ShapeCubic>& cb,unsigned depth) {
  if(depth>=64 || keys.size()*path.contours.size()>=65536)
    throw std::runtime_error("Deformation exhausted its temporal depth/65,536-key budget; shorten the animation.");
  const auto& left=sample(std::nextafter(b,a),false);
  const double tolerance=path.budget.tolerance/2;
  const bool jump=path.error(left,cb,cb,0)>tolerance/8;
  double worst=path.error(left,jump?ca:cb,jump?ca:cb,0),split=(a+b)/2;
  const double count=std::max(8.,std::ceil((b-a)*4));
  for(double i=1;i<count;++i) {
    const double t=i/count,frame=std::lerp(a,b,t);const auto& actual=sample(frame);
    const double e=path.error(actual,ca,jump?ca:cb,t);
    if(e>worst) {worst=e;split=frame;}
  }
  if(worst>tolerance) {
    if(split-a<1e-6 || b-split<1e-6)
      throw std::runtime_error("Deformation changes below the supported fractional-key precision; reduce its speed/strength.");
    const auto& middle=sample(split);
    interval(a,split,ca,middle,depth+1);interval(split,b,middle,cb,depth+1);return;
  }
  keys.push_back({a,ca,jump});error=std::max(error,worst);
  cache.erase(cache.begin(),cache.lower_bound(a));
}
std::vector<ShapeKey> TemporalFit::run(const std::set<double>& events) {
  // A temporal probe may discover additional spatial curvature. Refine the
  // one source-parameter schedule, discard stale arrays and restart. No frame
  // can retain a different topology, even at a zero-strength endpoint.
  for(unsigned attempt=0;attempt<32;++attempt) {
    cache.clear();sizes.clear();baseline_frames.clear();keys.clear();error=0;
    try {
      auto a=events.begin();
      for(auto b=std::next(a);b!=events.end();a=b,++b)interval(*a,*b,sample(*a),sample(*b));
      keys.push_back({*events.rbegin(),sample(*events.rbegin())});
      path.budget.spatial_error=std::max(path.budget.spatial_error,path.spatial_error);
      path.budget.temporal_error=std::max(path.budget.temporal_error,error);
      return keys;
    } catch(const ShapeScheduleChanged&) {}
  }
  throw std::runtime_error("Coherent deformation exceeded 32 shared-schedule refinements; reduce source detail/frequency.");
}
}  // namespace vecto::core
