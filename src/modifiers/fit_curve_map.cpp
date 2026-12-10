#include "fit_curve_map.hpp"
#include "deformer_field_parameters.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
Rect fit_curve_source_bounds(const CanonicalPath& path) noexcept {
  using namespace geometry::point_math;
  // A float-derived cached width/height can round inward by a few microunits.
  // Include the actual curve extrema rather than enlarging the domain tolerance.
  auto bounds=path.bounds;bool first=false;Point current{},start{};
  for(const auto& e:path.elements) {
    switch(e.verb) {
      case PathVerb::move: current=start=e.points[0];include_point(bounds,first,current);break;
      case PathVerb::line: current=e.points[0];include_point(bounds,first,current);break;
      case PathVerb::quadratic:
        include_cubic_extrema(bounds,first,{current,lerp(current,e.points[0],2./3),lerp(e.points[1],e.points[0],2./3),e.points[1]});
        current=e.points[1];break;
      case PathVerb::cubic:
        include_cubic_extrema(bounds,first,{current,e.points[0],e.points[1],e.points[2]});current=e.points[2];break;
      case PathVerb::close: current=start;break;
    }
  }
  return bounds;
}
fit_detail::SurfaceSample FitCurvePlan::sample(Point point) const noexcept {
  const auto& cage=envelope->cage;
  const double u=std::clamp((point.x-cage.x)/cage.width,0.,1.),v=std::clamp((point.y-cage.y)/cage.height,0.,1.);
  auto value=patches[envelope->patch_at(u,v)].sample(u,v);
  value.du=fit_detail::mul(value.du,1/cage.width);value.dv=fit_detail::mul(value.dv,1/cage.height);
  return value;
}
std::shared_ptr<const FitCurvePlan> prepare_fit_curve(const BendIntent& intent,Rect cage,const BendEvaluationContext& context) {
  using namespace fit_detail;
  const double tolerance=.01/std::max(1e-12,geometry::point_math::maximum_scale(context.host_to_document));
  std::shared_ptr<const Envelope> envelope;
  std::shared_ptr<const PreparedBoundary> prepared;auto* cache=context.fit_curve_cache;
  if(cache)for(const auto& cached:cache->plans) {
    const auto& e=*cached->envelope;
    if(e.tolerance==tolerance&&e.smoothing==intent.fit_curve.smoothing&&
        (e.boundary==context.spline_path||(e.boundary&&context.spline_path&&
         e.boundary->fill_rule==context.spline_path->fill_rule&&e.boundary->elements==context.spline_path->elements))) {
      prepared=e.prepared;
      if(e.cage==cage&&e.offset==intent.fit_curve.offset) {envelope=cached->envelope;break;}
    }
  }
  if(!envelope)envelope=make_envelope(context.spline_path,cage,intent.fit_curve.offset,tolerance,intent.fit_curve.smoothing,std::move(prepared));
  auto plan=std::make_shared<FitCurvePlan>();plan->envelope=envelope;plan->warning=envelope->warning;
  if(!plan->warning) {
    for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x) {
      const Point point{cage.x+cage.width*x/3.,cage.y+cage.height*y/3.};
      const double value=deformer_parameter_field_value(context,kFitCurvePreservation,intent.fit_curve.preservation,0,point,nullptr,0,0);
      plan->preservation[y*4+x]=std::isfinite(value)?std::clamp(value,0.,100.):intent.fit_curve.preservation;
    }
    if(cache)for(std::size_t i=0;i<cache->plans.size();++i)if(cache->plans[i]->envelope==envelope&&cache->plans[i]->preservation==plan->preservation) {
      auto found=cache->plans[i];cache->plans.erase(cache->plans.begin()+static_cast<std::ptrdiff_t>(i));
      cache->plans.insert(cache->plans.begin(),found);return found;
    }
    if(!optimize_envelope(*envelope,plan->preservation,plan->patches))
      plan->warning="Fit could not converge to a fold-free envelope. Adjust Boundary Offset or the boundary shape.";
  }
  if(cache) {
    cache->plans.insert(cache->plans.begin(),plan);std::size_t bytes{},keep{};
    for(const auto& value:cache->plans) {
      bytes+=sizeof(FitCurvePlan)+value->envelope->bytes()+value->patches.capacity()*sizeof(SurfacePatch);
      for(const auto& patch:value->patches)bytes+=patch.controls.capacity()*sizeof(Point);
      if(bytes>16*1024*1024||keep==8)break;
      ++keep;
    }
    cache->plans.resize(keep);
  }
  return plan;
}
bool fit_curve_contains(Rect cage,Rect bounds) noexcept {
  const double epsilon=1e-9*std::max(cage.width,cage.height);
  return bounds.x>=cage.x-epsilon&&bounds.y>=cage.y-epsilon&&
      bounds.x+bounds.width<=cage.x+cage.width+epsilon&&bounds.y+bounds.height<=cage.y+cage.height+epsilon;
}
DeformerPointMapResult fit_curve_point(Point point,const BendIntent& intent,const BendEvaluationContext& context) noexcept {
  if(!context.fit_curve_plan)return {std::nullopt,"Fit to Curve has no prepared source domain"};
  const auto& plan=*context.fit_curve_plan;
  if(plan.warning)return {std::nullopt,plan.warning};
  if(!fit_curve_contains(plan.envelope->cage,{point.x,point.y,0,0}))return {std::nullopt,"Fit to Curve input lies outside its source cage"};
  double strength=intent.fit_curve.strength*.01;
  if(context.field_value) {
    const auto field=context.field_value(point,nullptr,0,intent.fit_curve.strength);
    strength=std::clamp(field.value*.01,0.,1.)*std::clamp(field.mask,0.,1.);
  } else if(context.influence)strength*=std::clamp(context.influence(point),0.,1.);
  if(!std::isfinite(strength))return {std::nullopt,"Fit Strength field produced a non-finite value"};
  return {fit_detail::lerp(point,plan.sample(point).point,strength),std::nullopt};
}
} // namespace vecto::core
