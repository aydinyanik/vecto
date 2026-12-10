#pragma once
#include "vecto/core/work_pool.hpp"
#include "inflate_prepared_path.hpp"
#include "path_field_influence.hpp"
#include "vecto/geometry/cubic_interpolation.hpp"

namespace vecto::core::inflate_detail {
using StrengthCurve = std::array<Point,4>;

inline Point strength_curve_point(const StrengthCurve& p, double t) {
  const double u=1-t;
  return add(add(mul(p[0],u*u*u),mul(p[1],3*u*u*t)),
             add(mul(p[2],3*u*t*t),mul(p[3],t*t*t)));
}
inline StrengthCurve strength_curve_part(const StrengthCurve& p, double a, double b) {
  const auto tangent=[&](double t) {
    return add(add(mul(sub(p[1],p[0]),3*(1-t)*(1-t)),
                   mul(sub(p[2],p[1]),6*(1-t)*t)),mul(sub(p[3],p[2]),3*t*t));
  };
  const auto start=strength_curve_point(p,a), end=strength_curve_point(p,b);
  return {start,add(start,mul(tangent(a),(b-a)/3)),
          sub(end,mul(tangent(b),(b-a)/3)),end};
}

// Pair exact source fragments with balloon spans. Interpolating only the skin's
// sampled control polygon would still round authored corners at zero Strength.
inline BendEvaluationResult blend_inflate_strength(
    const std::shared_ptr<const CanonicalPath>& input,
    const std::shared_ptr<const CanonicalPath>& balloon,
    const InflatePreparedPath& prepared, const BendIntent& intent,
    const BendEvaluationContext& context, std::optional<std::string> warning = {}) {
  if (!context.parameter_value) {
    if (intent.inflate.strength==0) return {input,warning,0,true};
    if (intent.inflate.strength==100) return {balloon,warning,prepared.points,false};
  }
  struct Fragment { StrengthCurve curve; std::size_t source; };
  struct Contour {
    std::size_t first{},end{},balloon_first{},skin{};
    std::vector<Fragment> fragments{};
    bool any_strength{},all_full{true},exhausted{};
  };
  std::vector<Contour> contours;
  std::size_t first{}, balloon_first{}, skin_index{};
  for (std::size_t c=0;c<prepared.contours;++c) {
    std::size_t end=first+1, balloon_end=balloon_first+1;
    while (end<input->elements.size() && input->elements[end].verb!=PathVerb::move) ++end;
    while (balloon_end<balloon->elements.size() && balloon->elements[balloon_end].verb!=PathVerb::move) ++balloon_end;
    const bool has_skin=skin_index<prepared.skins.size() && prepared.skins[skin_index].contour==c;
    contours.push_back({first,end,balloon_first,has_skin ? skin_index++ : prepared.skins.size()});
    first=end; balloon_first=balloon_end;
  }
  std::atomic_size_t fragments{};
  parallel_work(contours.size(),prepared.points*9*context.parallel_field_sample_work,[&](std::size_t c) {
    auto& result=contours[c];
    if (result.skin==prepared.skins.size()) return;
    const auto first=result.first, end=result.end, balloon_first=result.balloon_first;
    const auto& skin=prepared.skins[result.skin];
    const auto& contour=prepared.arc_length.contours[c];
    const auto count=skin.rest.size();
    auto& exhausted=result.exhausted;
    PathFieldInfluence influence{context,*input,&intent};
    BendIntent sampled; sampled.kind=DeformerKind::inflate;
    const auto strength=[&](Point point,double parameter) {
      sampled.inflate.strength=intent.inflate.strength;
      influence.parameters(sampled,point,parameter);
      const double value=std::clamp(sampled.inflate.strength/100,0.0,1.0);
      result.any_strength |= value!=0; result.all_full &= value==1;
      return value;
    };
    influence.element(first);
    for (std::size_t segment=0;segment<contour.segments.size();++segment) {
      const auto& arc=contour.segments[segment];
      if (arc.length<=1e-10) continue;
      const auto source=std::min(first+segment+1,end-1);
      influence.element(source);
      auto source_curve=arc.cubic;
      if (arc.kind==geometry::ArcLengthSegmentKind::line) {
        source_curve[1]=add(arc.cubic[0],mul(sub(arc.cubic[3],arc.cubic[0]),1.0/3));
        source_curve[2]=add(arc.cubic[0],mul(sub(arc.cubic[3],arc.cubic[0]),2.0/3));
      }
      const double begin=arc.cumulative/contour.length, end_u=(arc.cumulative+arc.length)/contour.length;
      std::vector<double> cuts{begin};
      for (auto knot=std::size_t(std::floor(begin*count))+1;knot<count && double(knot)/count<end_u;++knot)
        cuts.push_back(double(knot)/count);
      cuts.push_back(end_u);
      double source_a=0;
      for (std::size_t part=1;part<cuts.size();++part) {
        const double a=cuts[part-1], b=cuts[part];
        const double source_b=part+1==cuts.size() ? 1.0 :
            geometry::path_coordinate_at(prepared.arc_length,c,b).parameter;
        const auto span=std::min(count-1,std::size_t(std::floor((a+b)*.5*count)));
        const auto& element=balloon->elements[balloon_first+span+1];
        const auto start=span ? balloon->elements[balloon_first+span].points[2] :
                              balloon->elements[balloon_first].points[0];
        const auto from=strength_curve_part(source_curve,source_a,source_b);
        const auto to=strength_curve_part({start,element.points[0],element.points[1],element.points[2]},
            std::clamp(a*count-span,0.0,1.0),std::clamp(b*count-span,0.0,1.0));
        const auto evaluate=[&](double t) {
          const auto p=strength_curve_point(from,t), q=strength_curve_point(to,t);
          return add(p,mul(sub(q,p),strength(p,std::lerp(source_a,source_b,t))));
        };
        const auto emit=[&](const StrengthCurve& curve) {
          if (fragments.fetch_add(1,std::memory_order_relaxed)>=65536) { exhausted=true; return; }
          result.fragments.push_back({curve,source});
        };
        if (!context.parameter_value) {
          StrengthCurve curve;
          const double value=strength(from[0],source_a);
          for (std::size_t i=0;i<4;++i) curve[i]=add(from[i],mul(sub(to[i],from[i]),value));
          emit(curve);
        } else {
          using Samples=std::array<Point,9>;
          const auto fit=[&](auto&& self,double a_t,double b_t,int depth,const Samples& samples)->void {
            if (exhausted) return;
            const auto curve=geometry::interpolate_cubic_quarters(samples[0],samples[2],samples[6],samples[8]);
            double error{};
            for (const auto i:{1,3,4,5,7}) {
              const auto delta=sub(samples[i],strength_curve_point(curve,double(i)/8));
              error=std::max(error,dot(delta,delta));
            }
            if (error>1e-4) {
              if (depth==16) { exhausted=true; return; }
              const auto middle=(a_t+b_t)*.5;
              // The parent already sampled every even child knot. Reuse those
              // exact field values without reducing the independent error probes.
              for (int half=0;half<2 && !exhausted;++half) {
                const double start=half ? middle : a_t, end=half ? b_t : middle;
                Samples child;
                for (std::size_t i=0;i<child.size();++i)
                  child[i]=i%2 ? evaluate(std::lerp(start,end,double(i)/8)) : samples[half*4+i/2];
                self(self,start,end,depth+1,child);
              }
            } else emit(curve);
          };
          Samples samples;
          for (std::size_t i=0;i<samples.size();++i) samples[i]=evaluate(double(i)/8);
          fit(fit,0,1,0,samples);
        }
        if (exhausted) return;
        source_a=source_b;
      }
    }
  });
  auto output=std::make_shared<CanonicalPath>(); output->fill_rule=input->fill_rule;
  bool empty=true, any_strength=false, all_full=true;
  const auto append=[&](PathElement element,std::size_t source) {
    const auto index=output->elements.size(); output->elements.push_back(element);
    const std::size_t count=element.verb==PathVerb::cubic ? 3 :
        element.verb==PathVerb::quadratic ? 2 : element.verb==PathVerb::close ? 0 : 1;
    for (std::size_t i=0;i<count;++i) {
      const auto p=element.points[i]; auto& bounds=output->bounds;
      if (empty) { bounds={p.x,p.y,0,0}; empty=false; }
      else {
        const auto x=std::min(bounds.x,p.x), y=std::min(bounds.y,p.y);
        bounds={x,y,std::max(bounds.x+bounds.width,p.x)-x,std::max(bounds.y+bounds.height,p.y)-y};
      }
    }
    for (auto selection:input->selections) if (source>=selection.first && source<selection.end) {
      selection.first=index; selection.end=index+1; output->selections.push_back(std::move(selection));
    }
    for (auto anchor:input->point_anchors) if (source>=anchor.first && source<anchor.end) {
      anchor.first=index; anchor.end=index+1; output->point_anchors.push_back(std::move(anchor));
    }
  };
  for (const auto& contour:contours) {
    if (contour.exhausted) return {input,"Inflate Strength sampling budget exceeded",0,true};
    any_strength |= contour.any_strength; all_full &= contour.all_full;
    if (contour.skin==prepared.skins.size()) {
      for (auto i=contour.first;i<contour.end;++i) append(input->elements[i],i);
      continue;
    }
    if (!contour.fragments.empty()) append({PathVerb::move,{{contour.fragments.front().curve[0],{},{}}}},contour.first);
    for (const auto& fragment:contour.fragments) {
      const auto& curve=fragment.curve;
      append({PathVerb::cubic,{{curve[1],curve[2],curve[3]}}},fragment.source);
    }
    append({PathVerb::close,{}},contour.end-1);
  }
  if (!any_strength) return {input,warning,0,true};
  if (all_full) return {balloon,warning,prepared.points,false};
  return {output,warning,fragments.load(),false};
}
} // namespace vecto::core::inflate_detail
