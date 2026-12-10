#include "slice_extend_path.hpp"
#include "path_field_influence.hpp"
#include "vecto/geometry/cubic_interpolation.hpp"
#include "vecto/geometry/knife.hpp"
#include "vecto/core/point_population.hpp"

namespace vecto::core {
namespace {
using namespace slice_detail;
struct Nearest { Point normal{}; double signed_distance{}; };
Nearest nearest(const SliceExtendCutter& cutter, Point point, bool reverse) {
  double best=std::numeric_limits<double>::infinity(), runner=best;
  Point position{}, direction{}, runner_position{};
  for (const auto& p:cutter.spans) {
    // The span lies inside its control box. A span whose box is clearly farther
    // than the runner-up can change neither the nearest point nor the runner-up.
    if (runner<std::numeric_limits<double>::infinity()) {
      double lo_x=p[0].x, hi_x=p[0].x, lo_y=p[0].y, hi_y=p[0].y, scale=1;
      for (const auto& c:p) {
        lo_x=std::min(lo_x,c.x); hi_x=std::max(hi_x,c.x); lo_y=std::min(lo_y,c.y); hi_y=std::max(hi_y,c.y);
        scale=std::max({scale,std::abs(c.x),std::abs(c.y)});
      }
      const double slack=1e-9*std::max({scale,std::abs(point.x),std::abs(point.y)});
      const double gx=std::max({lo_x-point.x,point.x-hi_x,0.0}), gy=std::max({lo_y-point.y,point.y-hi_y,0.0});
      const double gap_x=std::max(gx-slack,0.0), gap_y=std::max(gy-slack,0.0);
      if (gap_x*gap_x+gap_y*gap_y>runner*(1+1e-9)) continue;
    }
    double t{}, square=std::numeric_limits<double>::infinity();
    for (unsigned i=0;i<=16;++i) {
      const double u=double(i)/16;
      const auto delta=sub(point,at(p,u));
      if (dot(delta,delta)<square) { square=dot(delta,delta); t=u; }
    }
    for (unsigned i=0;i<8;++i) {
      const auto q=at(p,t), d=tangent(p,t);
      const auto dd=mul(mix(add(sub(p[2],mul(p[1],2)),p[0]),
                            add(sub(p[3],mul(p[2],2)),p[1]),t),6);
      const double denominator=dot(d,d)+dot(sub(q,point),dd);
      if (std::abs(denominator)<1e-16) break;
      const double next=std::clamp(t-dot(sub(q,point),d)/denominator,0.0,1.0);
      if (std::abs(next-t)<1e-12) break;
      t=next;
    }
    const auto q=at(p,t); square=dot(sub(point,q),sub(point,q));
    if (square<best) {
      if (length(sub(q,position))>1e-9) { runner=best; runner_position=position; }
      best=square; position=q; direction=unit(tangent(p,t));
      if (length(direction)<.5) direction=unit(sub(p[3],p[0]));
    } else if (square<runner && length(sub(q,position))>1e-9) { runner=square; runner_position=q; }
  }
  auto normal=mul(Point{direction.y,-direction.x},cutter.orientation);
  double distance=dot(sub(point,position),normal);
  if (cutter.closed) distance=(point_in_path(cutter.path,point) ? -1 : 1)*std::sqrt(best);
  // At a corner the closest point is the shared vertex. Its normal cone is a
  // continuous fan, rather than whichever adjacent span happened to win a tie.
  if (best>1e-16) {
    auto away=unit(sub(point,position));
    // On a medial axis two distinct cutter points tie; noise must not pick one.
    // Their bisector is the continuous limit from both sides.
    if (runner-best<=1e-9*std::max(1.0,best)) {
      const auto bisector=unit(add(away,unit(sub(point,runner_position))));
      if (length(bisector)>.5) away=bisector;
    }
    normal=mul(away,distance<0 ? -1 : 1);
  }
  if (reverse) { normal=mul(normal,-1); distance=-distance; }
  return {normal,distance};
}
bool all_closed(const CanonicalPath& path) {
  bool closed=true;
  for (const auto& e:path.elements) {
    if (e.verb==PathVerb::move) { if (!closed) return false; closed=false; }
    if (e.verb==PathVerb::close) closed=true;
  }
  return closed;
}
bool enclosed_by_contour(const CanonicalPath& path, Point point) {
  // Activation is about enclosure, not fill: a cutter inside a compound's
  // hole still separates its surrounding contours from the cutter's interior.
  CanonicalPath contour; contour.fill_rule=path.fill_rule;
  for (const auto& e:path.elements) {
    if (e.verb==PathVerb::move) contour.elements.clear();
    contour.elements.push_back(e);
    if (e.verb==PathVerb::close && point_in_path(contour,point)) return true;
  }
  return false;
}
} // namespace

std::shared_ptr<const SliceExtendPlan> prepare_slice_extend_path(
    const std::shared_ptr<const CanonicalPath>& input, const BendIntent& intent,
    const BendEvaluationContext& context) {
  auto plan=std::make_shared<SliceExtendPlan>(); plan->input=input; plan->rest=plan->target=input;
  if (!input || !context.slice_cutters) { plan->warning="Assign Slice Extend cutters"; return plan; }
  if (context.slice_cutters->warning) { plan->warning=context.slice_cutters->warning; return plan; }
  const auto& cutters=context.slice_cutters->curves;
  const auto& settings=intent.slice_extend;
  plan->closed=all_closed(*input);
  std::vector<CanonicalPath> seams;
  if (context.slice_plan) plan->active_cutters=context.slice_plan->active_cutters;
  else for (std::size_t i=0;i<cutters.size();++i) {
    const auto split=geometry::cut_curve(*input,{}, {cutters[i].path},context.quality);
    if (split.warning) { plan->warning=split.warning; return plan; }
    const auto hits=std::ranges::count_if(split.fragments,[](const auto& f){return f.start>1e-10;});
    if (hits || (cutters[i].closed && !cutters[i].path.elements.empty() &&
        enclosed_by_contour(*input,cutters[i].path.elements.front().points[0]))) {
      if (!cutters[i].closed && plan->closed && hits%2) {
        plan->warning="Open cutter must cross the shape; enable Extend Ends"; return plan;
      }
      plan->active_cutters.push_back(i);
    }
  }
  if (plan->active_cutters.empty()) return plan;
  for (const auto i:plan->active_cutters) seams.push_back(cutters[i].path);
  const auto split=geometry::cut_curve(*input,{},seams,context.quality);
  if (split.warning) { plan->warning=split.warning; return plan; }
  auto rest=std::make_shared<CanonicalPath>(), target=std::make_shared<CanonicalPath>();
  rest->fill_rule=target->fill_rule=input->fill_rule;
  const auto input_table=geometry::build_arc_length_table(*input,context.quality);
  std::vector<std::size_t> contour_ends;
  for (std::size_t i=0;i<input->elements.size();++i) {
    if (input->elements[i].verb==PathVerb::move) contour_ends.push_back(i);
    if (!contour_ends.empty()) contour_ends.back()=i;
  }
  std::size_t contour=std::numeric_limits<std::size_t>::max();
  Point first_source{}, first_target{}, previous_target{};
  bool moved=false, failed=false;
  const auto append=[&](PathElement before,PathElement after,const CanonicalPath& source,std::size_t element) {
    if (target->elements.size()>=65536) { failed=true; return; }
    for (const auto p:after.points) if (!is_finite(p.x)||!is_finite(p.y)) { failed=true; return; }
    const auto begin=target->elements.size(); rest->elements.push_back(before); target->elements.push_back(after);
    inherit_selection(source,element,*target,begin); inherit_selection(source,element,*rest,begin);
  };
  const auto close=[&]() {
    if (contour>=input_table.contours.size() || !input_table.contours[contour].closed) return;
    const auto source=contour_ends[contour];
    if (length(sub(previous_target,first_target))>1e-10)
      append({PathVerb::line,{{first_source}}},{PathVerb::line,{{first_target}}},*input,source);
    append({PathVerb::close,{}},{PathVerb::close,{}},*input,source);
  };
  for (const auto& fragment:split.fragments) {
    const auto& path=fragment.path;
    if (path.elements.empty()) continue;
    const auto middle=geometry::path_coordinate_at(input_table,fragment.contour,(fragment.start+fragment.end)*.5).point;
    std::vector<bool> sides;
    for (const auto index:plan->active_cutters)
      sides.push_back(nearest(cutters[index],middle,settings.reverse).signed_distance>=0);
    PathFieldInfluence fields{context,path,&intent};
    const auto map=[&](Point p,double t) {
      const auto [primary,mask]=fields.value_and_amount(p,t);
      const double distance=std::clamp(fields.parameter(kSliceExtendDistance,primary,0,p,t),-1e6,1e6)*mask;
      plan->retracting|=distance<0;
      Point delta{};
      for (std::size_t i=0;i<plan->active_cutters.size();++i) {
        const auto n=nearest(cutters[plan->active_cutters[i]],p,settings.reverse);
        double weight=sides[i] ? 1 : 0;
        if (settings.blend_width>1e-9) {
          weight=std::clamp(.5+n.signed_distance/settings.blend_width,0.0,1.0);
          if (settings.smooth) weight=weight*weight*(3-2*weight);
        }
        if (settings.symmetric) weight-=.5;
        delta=add(delta,mul(n.normal,distance*weight));
      }
      moved|=length(delta)>1e-12;
      return add(p,delta);
    };
    fields.element(0);
    Point current=path.elements.front().points[0], start=current;
    const auto mapped_start=map(current,1);
    if (fragment.contour!=contour) {
      close(); contour=fragment.contour; first_source=current; first_target=mapped_start;
      append({PathVerb::move,{{current}}},{PathVerb::move,{{mapped_start}}},path,0);
    } else if (length(sub(previous_target,mapped_start))>1e-10)
      append({PathVerb::line,{{current}}},{PathVerb::line,{{mapped_start}}},path,0);
    previous_target=mapped_start;
    for (std::size_t e=1;e<path.elements.size();++e) {
      fields.element(e);
      const auto source=cubic(current,start,path.elements[e]);
      const bool has_fields=context.parameter_value||context.field_value||context.influence||context.component_influence;
      double speed{};
      for (unsigned j=1;j<4;++j) speed=std::max(speed,3*length(sub(source[j],source[j-1])));
      const auto fit=[&](auto&& self,double a,double b,unsigned depth)->void {
        if (failed) return;
        std::array<Point,9> samples;
        for (unsigned i=0;i<9;++i) { const double t=std::lerp(a,b,double(i)/8); samples[i]=map(at(source,t),t); }
        const auto curve=geometry::interpolate_cubic_quarters(samples[0],samples[2],samples[6],samples[8]);
        double error{};
        for (const unsigned probe:{1U,3U,4U,5U,7U}) error=std::max(error,length(sub(samples[probe],at(curve,double(probe)/8))));
        if (error>.01 || (has_fields && speed*(b-a)>4)) {
          if (depth>=18) {
            if (speed*(b-a)>.01) { failed=true; return; }
            // On the concave side, equally near cutter branches can exchange
            // which normal wins. That jump cannot be fitted by a smooth cubic.
            // Once localized below source tolerance, join its sampled limits
            // explicitly; paired rest/target edges keep contact limiting valid.
            for (unsigned i=1;i<samples.size();++i)
              append({PathVerb::line,{{at(source,std::lerp(a,b,double(i)/8))}}},
                     {PathVerb::line,{{samples[i]}}},path,e);
            previous_target=samples.back(); return;
          }
          self(self,a,(a+b)*.5,depth+1); self(self,(a+b)*.5,b,depth+1); return;
        }
        const auto original=geometry::interpolate_cubic_quarters(at(source,a),at(source,std::lerp(a,b,.25)),
            at(source,std::lerp(a,b,.75)),at(source,b));
        append({PathVerb::cubic,{{original[1],original[2],original[3]}}},
               {PathVerb::cubic,{{curve[1],curve[2],curve[3]}}},path,e);
        previous_target=curve[3];
      };
      fit(fit,0,1,0); current=source[3];
    }
    if (failed) break;
  }
  close();
  if (failed) { plan->warning="Slice Extend numerical curve fit exceeded its budget; source retained"; return plan; }
  if (!moved) return plan;
  update_bounds(*rest); update_bounds(*target);
  plan->push_direction=unit(sub({target->bounds.x+target->bounds.width*.5,target->bounds.y+target->bounds.height*.5},
      {rest->bounds.x+rest->bounds.width*.5,rest->bounds.y+rest->bounds.height*.5}));
  plan->rest=std::move(rest); plan->target=std::move(target); return plan;
}

std::shared_ptr<const CanonicalPath> slice_extend_at(const SliceExtendPlan& plan,double amount) {
  if (amount<=0 || plan.target==plan.input) return plan.input;
  if (amount>=1 && !plan.retracting) return plan.target;
  auto output=std::make_shared<CanonicalPath>(*plan.target);
  for (std::size_t e=0;e<output->elements.size();++e)
    for (unsigned p=0;p<3;++p) output->elements[e].points[p]=mix(plan.rest->elements[e].points[p],output->elements[e].points[p],amount);
  update_bounds(*output);
  if (plan.retracting && plan.closed) {
    const auto normalized=normalize_canonical_fill(*output);
    if (!normalized.warning && normalized.path) return normalized.path;
  }
  return output;
}
BendEvaluationResult evaluate_slice_extend_path(const std::shared_ptr<const CanonicalPath>& input,
    const BendIntent& intent,const BendEvaluationContext& context) {
  auto plan=context.slice_plan;
  if (!plan || !input || !plan->input || *input!=*plan->input)
    plan=prepare_slice_extend_path(input,intent,context);
  return {slice_extend_at(*plan,context.slice_fraction),plan->warning,
      plan->target ? plan->target->elements.size() : 0,plan->target==input};
}
} // namespace vecto::core
