#include "fit_curve_map.hpp"
#include "path_field_influence.hpp"
#include "../geometry/point_math.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
using namespace fit_detail;
class PathMapper final {
 public:
  PathMapper(const CanonicalPath& input,const BendIntent& intent,const BendEvaluationContext& context)
      : input_(input),plan_(*context.fit_curve_plan),field_(context,input,&intent),
        varying_(context.field_value||context.influence||context.component_influence),
          tolerance_(plan_.envelope->tolerance*.25) { output.fill_rule=input.fill_rule; }
  CanonicalPath output;
  bool run() {
    Point current{},start{},mapped_start{};bool active=false;
    for(std::size_t i=0;i<input_.elements.size();++i) {
      const auto& e=input_.elements[i];const auto first=output.elements.size();field_.element(i);
      if(e.verb==PathVerb::move) {
        current=start=e.points[0];active=true;
        mapped_start=mapped(current,1);emit({PathVerb::move,{{mapped_start}}});
      } else if(active) {
        if(e.verb==PathVerb::line) { begin_curve({current,lerp(current,e.points[0],1./3),lerp(current,e.points[0],2./3),e.points[0]});current=e.points[0]; }
        else if(e.verb==PathVerb::quadratic) {
          begin_curve({current,lerp(current,e.points[0],2./3),lerp(e.points[1],e.points[0],2./3),e.points[1]});
          current=e.points[1];
        } else if(e.verb==PathVerb::cubic) { begin_curve({current,e.points[0],e.points[1],e.points[2]});current=e.points[2]; }
        else if(e.verb==PathVerb::close) {
          if(current!=start)begin_curve({current,lerp(current,start,1./3),lerp(current,start,2./3),start});
          if(!output.elements.empty()) {
            auto& last=output.elements.back();
            if(last.verb==PathVerb::line)last.points[0]=mapped_start;
            if(last.verb==PathVerb::cubic)last.points[2]=mapped_start;
          }
          emit({PathVerb::close,{}});current=start;
        }
      }
      if(failed_)return false;
      inherit_selection(input_,i,output,first);
      for (const auto& anchor : input_.point_anchors) {
        if (i >= anchor.first && i < anchor.end && first < output.elements.size()) {
          output.point_anchors.push_back(
              {anchor.anchor, output.elements.size() - 1, output.elements.size()});
        }
      }
    }
    return true;
  }
 private:
  double strength(Point p,double t) {
    const auto [value,amount]=field_.value_and_amount(p,t);
    const double result=std::clamp(value*.01,0.,1.)*std::clamp(amount,0.,1.);
    if(!std::isfinite(result)) { failed_=true;return 0; }
    return result;
  }
  Point mapped(Point p,double t) {
    if(!fit_curve_contains(plan_.envelope->cage,{p.x,p.y,0,0})) {
      failed_=true;return p;
    }
    return lerp(p,plan_.sample(p).point,strength(p,t));
  }
  void emit(PathElement element) {
    if(output.elements.size()>=262144) { failed_=true;return; }
    if(element.verb==PathVerb::cubic) {
      geometry::point_math::include_cubic_extrema(output.bounds,first_bound_,{emitted_,element.points[0],element.points[1],element.points[2]});
      emitted_=element.points[2];
    } else if(element.verb!=PathVerb::close) {
      emitted_=element.points[0];geometry::point_math::include_point(output.bounds,first_bound_,emitted_);
    }
    output.elements.push_back(element);
  }
  static Point at(const Cubic& p,double t) {return geometry::point_math::cubic_point(p[0],p[1],p[2],p[3],t);}
  Point derivative(Point p,Point tangent,double t,double span) {
    const auto value=plan_.sample(p);
    auto result=lerp(tangent,add(mul(value.du,tangent.x),mul(value.dv,tangent.y)),strength(p,t));
    if(varying_) {
      const double a=std::max(0.,t-1e-5),b=std::min(1.,t+1e-5);
      const double change=(strength(at(original_,b),b)-strength(at(original_,a),a))*span/(b-a);
      result=add(result,mul(sub(value.point,p),change));
    }
    return result;
  }
  void begin_curve(const Cubic& curve) {original_=curve;refit(curve,0,1,0);}
  void refit(const Cubic& p,double ta,double tb,int depth) {
    if(failed_)return;
    const auto a=mapped(p[0],ta),b=mapped(p[3],tb);
    const Cubic q{a,add(a,mul(derivative(p[0],mul(sub(p[1],p[0]),3),ta,tb-ta),1./3)),
        sub(b,mul(derivative(p[3],mul(sub(p[3],p[2]),3),tb,tb-ta),1./3)),b};
    double error{};const double initial=strength(p[0],ta);bool changes=strength(p[3],tb)!=initial;
    for(double t:{.125,.211324865405187,.25,.375,.5,.625,.75,.788675134594813,.875}) {
      const auto point=at(p,t);const double parameter=std::lerp(ta,tb,t);
      error=std::max(error,length(sub(mapped(point,parameter),at(q,t))));
      changes|=strength(point,parameter)!=initial;
    }
    const auto& cage=plan_.envelope->cage;
    if(error<=tolerance_&&(!changes||length(sub(p[3],p[0]))<=std::max(cage.width,cage.height)/128)) {
      emit({PathVerb::cubic,{{q[1],q[2],q[3]}}});return;
    }
    if(depth>=24) {
      failed_=true;return;
    }
    const double mid=(ta+tb)*.5;
    refit(cubic_interval(p,0,.5),ta,mid,depth+1);refit(cubic_interval(p,.5,1),mid,tb,depth+1);
  }
  const CanonicalPath& input_;
  const FitCurvePlan& plan_;
  PathFieldInfluence field_;
  bool varying_{},failed_{},first_bound_{true};
  double tolerance_{};
  Point emitted_{};
  Cubic original_{};
};
} // namespace
BendEvaluationResult evaluate_fit_curve_path(const std::shared_ptr<const CanonicalPath>& input,
    const BendIntent& intent,Rect cage,const BendEvaluationContext& context) {
  BendEvaluationResult result;result.path=input;result.passthrough=true;
  if(!input||input->elements.empty())return result;
  auto prepared=context;
  if(!prepared.fit_curve_plan)prepared.fit_curve_plan=prepare_fit_curve(intent,cage,context);
  if(prepared.fit_curve_plan->warning) { result.warning=prepared.fit_curve_plan->warning;return result; }
  if(!fit_curve_contains(cage,input->bounds)) { result.warning="Fit to Curve input lies outside its source cage";return result; }
  PathMapper mapper(*input,intent,prepared);
  if(!mapper.run()) { result.warning="Fit to Curve exceeded its vector refinement budget; input is passed through";return result; }
  result.subdivided_segments=mapper.output.elements.size();result.passthrough=false;
  result.path=std::make_shared<const CanonicalPath>(std::move(mapper.output));return result;
}
} // namespace vecto::core
