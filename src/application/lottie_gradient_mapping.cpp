#include "lottie_internal.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/motion_bake.hpp"
#include "vecto/core/transform_prefix.hpp"
#include <limits>
#include <numbers>
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
double magnification(const AffineTransform& q) {
  // sqrt(||M||1 * ||M||inf) bounds the matrix's largest singular value.
  return std::sqrt(std::max(std::abs(q.a)+std::abs(q.b),std::abs(q.c)+std::abs(q.d))*
      std::max(std::abs(q.a)+std::abs(q.c),std::abs(q.b)+std::abs(q.d)));
}
double pixels_per_unit(const Planner& plan,const Uuid& owner) {
  double scale=plan.result.scale;
  for(auto id=std::optional{owner};id && *id!=plan.result.artboard;id=plan.document.parent_of(*id)) {
    check(plan.stop);const auto* transform=plan.document.transform_of(*id);if(!transform)continue;
    double sx=std::abs(transform->scale.x),sy=std::abs(transform->scale.y);
    if(const auto found=plan.motion_bounds.find(id->text());found!=plan.motion_bounds.end()) {
      const auto& ranges=found->second;
      sx=std::max(std::abs(ranges[3].low),std::abs(ranges[3].high));
      sy=std::max(std::abs(ranges[4].low),std::abs(ranges[4].high));
    }
    // Rotation has norm one; independent animated scales use their full hulls.
    scale*=std::max(sx,sy)*magnification(transform_input_matrix(*transform));
    if(!std::isfinite(scale))throw std::runtime_error("Animated gradient mapping exceeds finite output scale bounds.");
  }
  return scale;
}
ScalarRange projected(ScalarRange a,ScalarRange c,double x,double y) {
  const double ax=a.low*x,bx=a.high*x,cy=c.low*y,dy=c.high*y;
  return {std::min(ax,bx)+std::min(cy,dy),std::max(ax,bx)+std::max(cy,dy)};
}
double distance_from_zero(ScalarRange range) {
  return range.low>0?range.low:range.high<0?-range.high:0;
}
constexpr std::array<std::string_view,4> matrix_fields{
    "mapping_transform.a","mapping_transform.b","mapping_transform.c","mapping_transform.d"};
bool proportional(const AnimationTrack& a,const AnimationTrack& b,double scale) {
  if(!std::isfinite(scale) || a.settings!=b.settings || a.keys.size()!=b.keys.size())return false;
  const auto same=[&](double x,double y) {
    y*=scale;return std::abs(x-y)<=1e-12*std::max({1e-12,std::abs(x),std::abs(y)});
  };
  const auto control=[&](const std::optional<Point>& x,const std::optional<Point>& y) {
    return x.has_value()==y.has_value() && (!x || (x->x==y->x && same(x->y,y->y)));
  };
  for(std::size_t i=0;i<a.keys.size();++i) {
    const auto& x=a.keys[i];const auto& y=b.keys[i];const auto& p=x.tangents;const auto& q=y.tangents;
    if(!std::holds_alternative<double>(x.value) || !std::holds_alternative<double>(y.value) ||
        x.frame!=y.frame || !same(std::get<double>(x.value),std::get<double>(y.value)) ||
        x.interpolation!=y.interpolation || x.procedure!=y.procedure || x.departure_procedure!=y.departure_procedure ||
        x.motion_connection!=y.motion_connection || p.mode!=q.mode ||
        p.incoming_weight!=q.incoming_weight || p.outgoing_weight!=q.outgoing_weight ||
        !same(p.incoming,q.incoming) || !same(p.outgoing,q.outgoing) ||
        !control(p.incoming_control,q.incoming_control) || !control(p.outgoing_control,q.outgoing_control))return false;
  }
  return true;
}
EvaluatedAppearanceEntry sample_mapping(const AnimatedPaint& paint,double frame,bool radial) {
  auto entry=paint.entry;
  for(const auto& [field,track]:paint.mapping) {
    if(!radial && field!="mapping_transform.a" && field!="mapping_transform.c" && field!="mapping_transform.tx")continue;
    const auto value=sample_track(*track,frame);
    if(!value || !std::holds_alternative<double>(*value) || !std::isfinite(std::get<double>(*value)))
      throw std::runtime_error("Invalid animated gradient mapping sample.");
    visit_material_animation_field(entry.material,field,[&](auto& member,double,double) {
      if constexpr(std::is_same_v<std::remove_cvref_t<decltype(member)>,double>)member=std::get<double>(*value);
      return true;
    });
  }
  return entry;
}
struct RadialBasis { bool warped{},oriented{};double aspect{1},angle_center{};bool piecewise{}; };
RadialBasis qualify_radial(const AnimatedPaint& paint,const EvaluatedAppearanceEntry& first,
    const std::array<ScalarRange,4>& ranges) {
  const auto m=first.material.mapping_transform;const std::array values{m.a,m.b,m.c,m.d};
  std::array<const AnimationTrack*,4> tracks{};
  for(const auto& [field,track]:paint.mapping)for(std::size_t i=0;i<4;++i)if(field==matrix_fields[i])tracks[i]=track;
  const auto group=[&](std::initializer_list<std::size_t> indices) {
    std::size_t reference=4;
    for(const auto i:indices)if(ranges[i].low!=ranges[i].high) {reference=i;break;}
    if(reference==4)return true;
    if(!tracks[reference] || values[reference]==0)return false;
    for(const auto i:indices) {
      if(ranges[i].low==0 && ranges[i].high==0)continue;
      // Compare whole authored functions, including controls and extrapolation,
      // so fixed row directions are qualified between keys as well as at them.
      if(!tracks[i] || !proportional(*tracks[i],*tracks[reference],values[i]/values[reference]))return false;
    }
    if(distance_from_zero(ranges[reference])==0)
      throw std::runtime_error("Animated radial mapping cannot exclude a singular radius over the export range; keep its scale envelope away from zero.");
    return true;
  };
  // Uniform motion retains the smaller endpoint-only path; independent row
  // scales retain their existing fixed affine basis.
  if(group({0,2}) && group({1,3}))return {!group({0,1,2,3})};
  const double norm=m.b*m.b+m.d*m.d,aspect=(m.a*m.d-m.b*m.c)/norm;
  const auto paired=[&](std::size_t a,std::size_t b,double scale) {
    if(ranges[a].low==ranges[a].high && ranges[b].low==ranges[b].high)
      return std::abs(values[a]-scale*values[b])<=1e-12*std::max({1e-12,std::abs(values[a]),std::abs(scale*values[b])});
    return tracks[a] && tracks[b] && proportional(*tracks[a],*tracks[b],scale);
  };
  // M = diag(aspect,1) * rotation(theta) * uniform_scale. Comparing whole
  // coefficient functions proves constant signed aspect, including reflections.
  if(norm<=1e-24 || !std::isfinite(aspect) || std::abs(aspect)<=1e-12 || !paired(0,3,aspect) || !paired(2,1,-aspect))
    throw std::runtime_error("Animated radial mapping needs fixed gradient axes or rotating orthogonal rows with a fixed aspect ratio and proportional coefficient pairs.");
  double center{};
  if(distance_from_zero(ranges[3])>0)center=m.d>0?0:std::numbers::pi;
  else if(distance_from_zero(ranges[1])>0)center=m.b>0?std::numbers::pi/2:-std::numbers::pi/2;
  else return {true,true,aspect,0,true};
  // A sign-stable coefficient confines the angle to one half-plane. Choose its
  // branch once, avoiding false +/-180-degree jumps at fractional samples.
  return {true,true,aspect,center};
}
using Cubic=std::array<Point,4>;
std::pair<Cubic,Cubic> split(const Cubic& p,double t) {
  const auto mix=[&](Point a,Point b) {return Point{std::lerp(a.x,b.x,t),std::lerp(a.y,b.y,t)};};
  const auto a=mix(p[0],p[1]),b=mix(p[1],p[2]),c=mix(p[2],p[3]);
  const auto d=mix(a,b),e=mix(b,c),m=mix(d,e);
  return {{{p[0],a,d,m}},{{m,e,c,p[3]}}};
}
double parameter(const Cubic& p,double frame,bool upper) {
  if(frame<=p[0].x)return 0;
  if(frame>=p[3].x)return 1;
  double low=0,high=1;
  for(unsigned i=0;i<64;++i) {
    const auto mid=(low+high)/2;
    if(split(p,mid).first[3].x<=frame)low=mid;else high=mid;
  }
  // Outward brackets retain a conservative hull when time inversion rounds.
  return upper?high:low;
}
ScalarRange interval_range(const GradientScalarCurve& curve,double start,double end) {
  auto found=std::ranges::upper_bound(curve,start,{},[](const Cubic& p){return p[0].x;});
  if(found==curve.begin())throw std::runtime_error("Missing radial coefficient interval.");
  auto p=*std::prev(found);
  if(end>p[3].x)throw std::runtime_error("Unsplit radial coefficient interval.");
  p=split(p,parameter(p,end,true)).first;
  p=split(p,parameter(p,start,false)).second;
  ScalarRange range{p[0].y,p[0].y};
  for(const auto point:p) {range.low=std::min(range.low,point.y);range.high=std::max(range.high,point.y);}
  const double guard=64*std::numeric_limits<double>::epsilon()*std::max({1.,std::abs(range.low),std::abs(range.high)});
  return {range.low-guard,range.high+guard};
}
struct AngleSpan { double start{},center{}; };
struct RotationInterval { double start{},end{},center{}; };
std::vector<RotationInterval> procedural_rotation_intervals(Planner& plan,
    const std::array<const AnimationTrack*,2>& tracks) {
  const auto* y=tracks[0];const auto* x=tracks[1];
  if(!x || !y || x->keys.size()!=y->keys.size() || x->settings!=y->settings)
    throw std::runtime_error("Procedural radial rotation needs synchronized coefficient keys and playback settings.");
  if(x->settings.before!=AnimationExtrapolation::hold || x->settings.after!=AnimationExtrapolation::hold)
    throw std::runtime_error("Procedural radial rotation beyond a half-plane currently needs Hold extrapolation; repeated coefficient intervals need qualification.");
  const double start=plan.range_start(),end=plan.range_end();
  std::vector<RotationInterval> result;
  const auto point=[&](std::size_t i) {return Point{std::get<double>(x->keys[i].value),std::get<double>(y->keys[i].value)};};
  const auto add=[&](double a,double b,Point p,Point q) {
    a=std::max(a,start);b=std::min(b,end);if(a>=b)return;
    // Both coefficients are p + (q-p)*f(t), with the same canonical progress.
    // A normal to that line has constant projection even during arbitrary
    // overshoot or endpoint-profile joins. No sampled/baked hull is a proof here.
    const Point delta{q.x-p.x,q.y-p.y};const double length=std::hypot(delta.x,delta.y);
    Point normal=length>0?Point{-delta.y/length,delta.x/length}:p;
    double margin=length>0?normal.x*p.x+normal.y*p.y:std::hypot(p.x,p.y);
    const double guard=64*std::numeric_limits<double>::epsilon()*std::max({1.,std::hypot(p.x,p.y),std::hypot(q.x,q.y)});
    if(!std::isfinite(margin) || std::abs(margin)<=1e-12+guard)
      throw std::runtime_error("Procedural radial rotation cannot exclude a singular radius over a coefficient interval; its shared-progress line must exclude zero.");
    if(margin<0)normal={-normal.x,-normal.y};
    result.push_back({a,b,std::atan2(normal.y,normal.x)});
    if(result.size()>kMotionBakeKeyLimit)throw std::runtime_error("Radial rotation exceeds 65,536 temporal events.");
  };
  for(std::size_t i=0;i<x->keys.size();++i) {
    check(plan.stop);const auto& a=x->keys[i];const auto& b=y->keys[i];
    if(a.frame!=b.frame || a.interpolation!=b.interpolation || a.procedure!=b.procedure ||
        a.departure_procedure!=b.departure_procedure || a.motion_connection!=b.motion_connection)
      throw std::runtime_error("Procedural radial rotation needs synchronized coefficient progress profiles.");
    if(i+1==x->keys.size())break;
    if(!a.procedure && !a.departure_procedure && a.interpolation==AnimationInterpolation::spline)
      throw std::runtime_error("Procedural radial rotation needs shared progress profiles or linear/Step companion intervals; mixed ordinary splines need qualification.");
    if(animation_tail_end(*x,i)>x->keys[i+1].frame || animation_tail_end(*y,i)>y->keys[i+1].frame)
      throw std::runtime_error("Procedural radial rotation with overlapping return-crossing tails needs whole-interval qualification.");
  }
  add(start,x->keys.front().frame,point(0),point(0));
  for(std::size_t i=0;i+1<x->keys.size();++i)add(x->keys[i].frame,x->keys[i+1].frame,point(i),point(i+1));
  add(x->keys.back().frame,end,point(x->keys.size()-1),point(x->keys.size()-1));
  return result;
}
std::vector<AngleSpan> rotation_branches(Planner& plan,const AnimatedPaint& paint,
    const std::array<GradientScalarCurve,2>& curves,std::set<double>& events) {
  std::array<const AnimationTrack*,2> coefficient_tracks{};bool procedural{};
  for(const auto& [field,track]:paint.mapping)if(field==matrix_fields[1] || field==matrix_fields[3]) {
    coefficient_tracks[field==matrix_fields[1]?0:1]=track;
    for(std::size_t i=0;i+1<track->keys.size();++i)procedural|=track->keys[i].procedure.has_value() || track->keys[i].departure_procedure.has_value();
  }
  const double start=plan.range_start(),end=plan.range_end(),turn=2*std::numbers::pi;
  std::set<double> partitions{start,end};
  for(const auto& curve:curves)for(const auto& p:curve)for(const auto t:{p[0].x,p[3].x})
    if(t>start && t<end)partitions.insert(t);
  if(partitions.size()>kMotionBakeKeyLimit)throw std::runtime_error("Radial rotation exceeds 65,536 temporal events.");
  const auto angle=[&](double frame) {
    check(plan.stop);
    if(++plan.result.scalar_samples+plan.result.color_samples>kMotionBakeSampleLimit)
      throw std::runtime_error("Lottie exceeds 1,000,000 scalar/color probes; shorten the animation range.");
    const auto m=sample_mapping(paint,frame,true).material.mapping_transform;
    if(std::hypot(m.b,m.d)<=1e-12)throw std::runtime_error("Animated radial mapping cannot exclude a singular radius over the export range.");
    return std::atan2(m.b,m.d);
  };
  std::vector<AngleSpan> spans;double previous=angle(start);std::size_t visits{};
  const auto append=[&](double a,double b,double center) {
    const double first=center+std::remainder(angle(a)-center,turn);
    center+=turn*std::round((previous-first)/turn);
    spans.push_back({a,center});events.insert(a);
    if(events.size()>kMotionBakeKeyLimit)throw std::runtime_error("Radial rotation exceeds 65,536 temporal events.");
    previous=center+std::remainder(angle(std::nextafter(b,a))-center,turn);
  };
  if(procedural) {
    for(const auto& interval:procedural_rotation_intervals(plan,coefficient_tracks))
      append(interval.start,interval.end,interval.center);
    (void)angle(end);return spans;
  }
  const auto qualify=[&](auto&& self,double a,double b,unsigned depth=0)->void {
    check(plan.stop);
    if(++visits>kMotionBakeKeyLimit)throw std::runtime_error("Radial rotation exceeds the 65,536 interval-bound budget.");
    const auto y=interval_range(curves[0],a,b),x=interval_range(curves[1],a,b);
    if(distance_from_zero(x)<=1e-12 && distance_from_zero(y)<=1e-12) {
      if(depth>=64 || b-a<=1e-7)
        throw std::runtime_error("Animated radial mapping cannot exclude a singular radius over the export range; separate its coefficient zero crossings.");
      const double mid=(a+b)/2;self(self,a,mid,depth+1);self(self,mid,b,depth+1);return;
    }
    const double center=distance_from_zero(x)>1e-12?(x.low>0?0:std::numbers::pi):
        (y.low>0?std::numbers::pi/2:-std::numbers::pi/2);
    append(a,b,center);
  };
  for(auto a=partitions.begin(),b=std::next(a);b!=partitions.end();a=b,++b)qualify(qualify,*a,*b);
  (void)angle(end);return spans;
}
}
std::optional<WorldMotion> world_motion(const Planner& plan,const Uuid& owner,const AffineTransform& bind_world) {
  if(!plan.moves(owner))return std::nullopt;
  struct Link { Uuid id;TransformIntent base;bool moving{};std::array<const AnimationTrack*,7> tracks{}; };
  static constexpr std::array channels{kTransformPositionX,kTransformPositionY,kTransformRotation,
      kTransformScaleX,kTransformScaleY,kTransformOriginX,kTransformOriginY};
  std::vector<Link> chain;WorldMotion result;
  for(auto id=std::optional{owner};id && *id!=plan.result.artboard;id=plan.document.parent_of(*id)) {
    check(plan.stop);
    if(const auto* transform=plan.document.transform_of(*id))chain.push_back({*id,*transform,plan.motion.contains(id->text())});
  }
  for(const auto& track:plan.document.base_animation_tracks())if(track.enabled && !track.keys.empty())
    for(auto& link:chain)if(link.moving && track.owner==link.id)
      if(const auto channel=std::ranges::find(channels,track.property);channel!=channels.end()) {
        link.tracks[std::size_t(channel-channels.begin())]=&track;result.tracks.push_back(&track);
      }
  // Local matrices at the snapshot's bind pose (nullopt) or at a source frame.
  const auto local=[](const Link& link,std::optional<double> frame) {
    auto t=link.base;
    if(link.moving) {
      std::array<double*,7> members{&t.position.x,&t.position.y,&t.rotation,&t.scale.x,&t.scale.y,&t.origin.x,&t.origin.y};
      for(std::size_t i=0;i<members.size();++i) {
        if(!frame) {*members[i]=i==3 || i==4?1.:0.;continue;}
        if(!link.tracks[i])continue;
        const auto value=sample_track(*link.tracks[i],*frame);
        if(!value || !std::holds_alternative<double>(*value) || !std::isfinite(std::get<double>(*value)))
          throw std::runtime_error("Invalid animated transform sample for World gradient mapping.");
        *members[i]=std::get<double>(*value);
      }
    }
    return affine_from(t);
  };
  AffineTransform bind;
  for(const auto& link:chain)bind=compose(local(link,std::nullopt),bind);
  const auto back=inverse(bind);
  if(!back)throw std::runtime_error("World gradient mapping needs an invertible bind-pose transform chain.");
  const auto prefix=compose(bind_world,*back);
  result.at=[chain,local,prefix](double frame) {
    AffineTransform world;
    for(const auto& link:chain)world=compose(local(link,frame),world);
    return compose(prefix,world);
  };
  return result;
}
GradientMapping gradient_mapping(Planner& plan,const AnimatedPaint& paint,double extent,
    std::optional<AffineTransform>& coordinates,const WorldMotion* world) {
  std::set<double> events;
  std::vector<const AnimationTrack*> tracks;
  if(world)tracks=world->tracks;
  // Mapping samples follow the owner chain for World-mapped moving artwork.
  const auto mapped=[&](double frame,bool radial) {
    auto entry=sample_mapping(paint,frame,radial);
    if(world)entry.mapping_world=world->at(frame);
    return entry;
  };
  const bool radial=paint.entry.material.type==FillMaterialType::radial_gradient;
  const auto base=paint.entry.material.mapping_transform;
  std::array<GradientScalarCurve,2> coefficient_curves;
  for(std::size_t i=0;i<2;++i) {
    const double a=plan.range_start(),b=plan.range_end(),v=i==0?base.b:base.d;
    coefficient_curves[i].push_back({{{a,v},{a,v},{b,v},{b,v}}});
  }
  std::array<ScalarRange,4> ranges{{{base.a,base.a},{base.b,base.b},{base.c,base.c},{base.d,base.d}}};
  for(const auto& [field,track]:paint.mapping) {
    // Linear ramps depend on the first row only. Dormant b/d/ty coefficients
    // remain accepted authored animation, without emitting ineffective keys.
    if(!radial && field!="mapping_transform.a" && field!="mapping_transform.c" && field!="mapping_transform.tx")continue;
    tracks.push_back(track);
    GradientScalarCurve* curve=nullptr;
    if(radial && (field==matrix_fields[1] || field==matrix_fields[3])) {
      curve=&coefficient_curves[field==matrix_fields[1]?0:1];curve->clear();
    }
    const auto range=gradient_scalar_events(plan,*track,events,false,curve);
    for(std::size_t i=0;i<4;++i)if(field==matrix_fields[i])ranges[i]=range;
  }
  RadialBasis basis;
  std::vector<AngleSpan> branches;
  if(radial) {
    auto first=mapped(plan.range_start(),true);
    basis=qualify_radial(paint,first,ranges);
    if(world && basis.warped)
      throw std::runtime_error("World-mapped radial gradients with independently animated axes on moving artwork need whole-range basis qualification.");
    if(basis.piecewise)branches=rotation_branches(plan,paint,coefficient_curves,events);
    if(basis.oriented)first.material.mapping_transform={};
    if(basis.warped)coordinates=gradient_coordinates(first);
  } else {
    auto local=paint.entry;local.material.mapping_transform={};
    const auto q=gradient_coordinates(local);
    const auto x=distance_from_zero(projected(ranges[0],ranges[2],q.a,q.b)),y=distance_from_zero(projected(ranges[0],ranges[2],q.c,q.d));
    if(x*x+y*y<1e-24)
      throw std::runtime_error("Animated linear-gradient mapping cannot exclude a degenerate axis over the export range; keep its coefficient envelopes away from a zero axis.");
  }
  const auto back=coordinates?inverse(*coordinates):std::optional{AffineTransform{}};
  if(!back)throw std::runtime_error("Singular radial mapping basis.");
  const auto bounds=coordinates?transformed_bounds(paint.entry.mapping_bounds,*coordinates):paint.entry.mapping_bounds;
  const double output_scale=pixels_per_unit(plan,paint.owner)*magnification(*back);
  if(!std::isfinite(output_scale))throw std::runtime_error("Animated gradient mapping exceeds finite output scale bounds.");
  if(basis.warped) {
    return sampled_gradient_warp(plan,tracks,[&](double frame) {
      const auto q=compose(gradient_coordinates(sample_mapping(paint,frame,true)),*back);
      const Point center{-q.tx,-q.ty};
      if(basis.oriented) {
        const double scale=std::hypot(q.b,q.d);
        if(scale<=1e-12)throw std::runtime_error("Degenerate rotating radial mapping sample.");
        const double branch=branches.empty()?basis.angle_center:
            std::prev(std::ranges::upper_bound(branches,frame,{},&AngleSpan::start))->center;
        const double angle=branch+std::remainder(std::atan2(q.b,q.d)-branch,2*std::numbers::pi);
        return GradientWarp{{center,{center.x+extent,center.y}},{1/scale,1/scale},{scale,scale},
            -angle*180/std::numbers::pi,basis.aspect};
      }
      if(q.a<=1e-12 || q.d<=1e-12 || std::max(std::abs(q.b),std::abs(q.c))>1e-10*std::max(q.a,q.d))
        throw std::runtime_error("Degenerate or changing-axis radial mapping sample.");
      return GradientWarp{{center,{center.x+extent,center.y}},{1/q.a,1/q.d},{q.a,q.d}};
    },bounds,extent,output_scale,events);
  }
  const auto sample=[&](double frame) {
    check(plan.stop);
    // The path is mapped once into the first pose's fixed gradient coordinates.
    // q(t) * inverse(q(first)) is circular for a proportional affine basis;
    // the static restoring shape transform preserves the exact ellipse/shear.
    const auto mapping=compose(gradient_coordinates(mapped(frame,radial)),*back);
    if(radial) {
      const auto center=inverse(mapping);
      if(!center || !circular_gradient_coordinates(mapping))throw std::runtime_error("Degenerate or noncircular animated radial mapping sample.");
      const Point start{center->tx,center->ty};
      return GradientAxis{start,{start.x+extent/std::hypot(mapping.a,mapping.b),start.y}};
    }
    const double n=mapping.a*mapping.a+mapping.c*mapping.c;
    if(!std::isfinite(n) || n<1e-24)throw std::runtime_error("Degenerate animated linear-gradient axis.");
    const Point start{-mapping.tx*mapping.a/n,-mapping.tx*mapping.c/n};
    return GradientAxis{start,{start.x+extent*mapping.a/n,start.y+extent*mapping.c/n}};
  };
  return {sampled_gradient_axis(plan,tracks,sample,bounds,extent,output_scale,radial,events),{},{}};
}
} // namespace vecto::application::lottie_detail
