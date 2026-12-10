#include "lottie_internal.hpp"
#include "vecto/core/animation_motion_features.hpp"
#include "vecto/core/motion_bake.hpp"
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
struct Key {
  double frame{},value{};
  Point out{1./3,1./3},in{2./3,2./3};
  bool hold{};
};
using Curve=std::vector<Key>;
std::string fixed(std::string value) { return "{\"a\":0,\"k\":"+value+'}'; }
std::string value(double v,int axis) {
  if(axis==1)return '['+number(v*100)+",100,100]";
  if(axis==2)return "[100,"+number(v*100)+",100]";
  return number(v);
}
double sample(const AnimationTrack& track,double frame) {
  const auto v=sample_track(track,frame);
  if(!v || !std::holds_alternative<double>(*v) || !std::isfinite(std::get<double>(*v)))
    throw std::runtime_error("Invalid numeric animation sample.");
  return std::get<double>(*v);
}
AnimationTrack prepare(Planner& plan,const AnimationTrack& source) {
  if(source.keys.size()>kMotionBakeKeyLimit)throw std::runtime_error("Scalar animation exceeds the 65,536 key budget.");
  MotionBakeRequest request;request.feature_aware=true;request.relative_tolerance=plan.tolerances.scalar_relative;
  for(std::size_t i=0;i+1<source.keys.size();++i)if(source.keys[i].procedure || source.keys[i].departure_procedure)
    request.intervals.push_back({source.id,source.keys[i].id});
  if(request.intervals.empty())return source;
  if(plan.result.scalar_samples>=kMotionBakeSampleLimit)throw std::runtime_error("Lottie scalar sample budget exhausted.");
  // Export is read-only. Editing locks must not prevent the shared baker from
  // preparing curves in a private document that is never installed in the editor.
  auto document=std::make_shared<Document>(plan.document);std::vector<Uuid> owners;
  for(auto id=std::optional{source.owner};id;id=plan.document.parent_of(*id))owners.push_back(*id);
  (void)document->set_locks(owners,{});
  // Bake authored motion (including its Hold tail), then apply the original
  // extrapolation period separately. A tail must never enlarge that period.
  (void)document->set_animation_track_settings(source.id,{});request.source=std::move(document);
  auto baked=prepare_motion_bake(std::move(request),plan.stop);check(plan.stop);
  plan.result.scalar_samples+=baked.samples;
  if(!baked.candidate)throw std::runtime_error("Procedural scalar conversion: "+baked.error);
  if(plan.result.scalar_samples>kMotionBakeSampleLimit)throw std::runtime_error("Lottie exceeds 1,000,000 scalar probes; shorten the export motion.");
  const auto* track=baked.candidate->find_base_animation_track(source.id);
  if(!track)throw std::runtime_error("Converted scalar track is missing.");
  for(const auto& summary:baked.tracks)plan.result.curve_probe_error=std::max(plan.result.curve_probe_error,summary.relative_probe_error);
  return *track;
}
void append_key(Curve& curve,Key key) {
  if(curve.size()>=kMotionBakeKeyLimit)throw std::runtime_error("Scalar animation exceeds the 65,536 key budget.");
  if(!curve.empty() && key.frame<=curve.back().frame)
    throw std::runtime_error("Spline subdivision exceeds fractional-frame numeric precision.");
  curve.push_back(key);
}
void spline_keys(Curve& curve,const std::array<Point,4>& p,const Key& source,double span,
    std::stop_token stop,unsigned depth=0) {
  check(stop);const double delta=p[3].y-p[0].y;
  const bool extended=p[1].x<p[0].x || p[1].x>p[3].x || p[2].x<p[0].x || p[2].x>p[3].x;
  if(extended || (delta==0 && (p[1].y!=p[0].y || p[2].y!=p[0].y))) {
    if(depth>=4)throw std::runtime_error("Spline subdivision exceeds time/value numeric precision.");
    double t=.5;
    if(extended) {
      // Split at the minimum time derivative. A monotonic cubic's two resulting
      // derivative control polygons are nonnegative, keeping both time handles
      // inside their new segment. This preserves even extended authored handles.
      const double a=p[1].x-p[0].x,b=p[2].x-p[1].x,c=p[3].x-p[2].x;
      t=(a-b)/(a-2*b+c);
      if(!std::isfinite(t) || t<=0 || t>=1)throw std::runtime_error("Spline time is not monotonically representable.");
    }
    // Equal-value excursions need midpoint/quarter splits because Lottie easing
    // is relative to the endpoint delta. All subdivision is exact de Casteljau.
    const auto mix=[&](Point a,Point b) {return Point{std::lerp(a.x,b.x,t),std::lerp(a.y,b.y,t)};};
    const auto a=mix(p[0],p[1]),b=mix(p[1],p[2]),c=mix(p[2],p[3]);
    const auto d=mix(a,b),e=mix(b,c),m=mix(d,e);
    spline_keys(curve,{p[0],a,d,m},source,span,stop,depth+1);
    spline_keys(curve,{m,e,c,p[3]},source,span,stop,depth+1);return;
  }
  Key key{source.frame+p[0].x*span,source.value+p[0].y};
  if(delta!=0) {
    const double duration=p[3].x-p[0].x;
    key.out={(p[1].x-p[0].x)/duration,(p[1].y-p[0].y)/delta};
    key.in={(p[2].x-p[0].x)/duration,(p[2].y-p[0].y)/delta};
  }
  append_key(curve,key);
}
Curve native_curve(const AnimationTrack& track,std::stop_token stop) {
  Curve curve;curve.reserve(track.keys.size());
  for(std::size_t i=0;i<track.keys.size();++i) {
    check(stop);const auto& source=track.keys[i];Key key{source.frame,std::get<double>(source.value)};
    key.hold=source.interpolation==AnimationInterpolation::step;
    if(i+1<track.keys.size() && source.interpolation==AnimationInterpolation::spline) {
      const auto delta=std::get<double>(track.keys[i+1].value)-key.value,span=track.keys[i+1].frame-key.frame;
      const auto a=animation_key_control(track,i,false),b=animation_key_control(track,i+1,true);
      const bool excursion=delta==0 && (a.y!=0 || b.y!=0);
      if(excursion) {key.out.x=a.x/span;key.in.x=1+b.x/span;}
      if(delta!=0) { key.out={a.x/span,a.y/delta};key.in={1+b.x/span,1+b.y/delta}; }
      if(excursion || key.out.x<0 || key.out.x>1 || key.in.x<0 || key.in.x>1) {
        spline_keys(curve,{{{0,0},{a.x/span,a.y},{1+b.x/span,delta+b.y},{1,delta}}},key,span,stop);continue;
      }
    }
    append_key(curve,key);
  }
  return curve;
}
bool repeating(AnimationExtrapolation mode) {
  return mode==AnimationExtrapolation::repeat || mode==AnimationExtrapolation::offset_repeat || mode==AnimationExtrapolation::oscillate;
}
struct AnimationCycle { double index;bool reversed;AnimationExtrapolation mode; };
// One finite-range repetition policy for exact scalar curves and sampled derived
// properties. Curve handles and motion-feature events remain adapter-specific.
std::vector<AnimationCycle> animation_cycles(const AnimationTrack& track,double start,double end,std::stop_token stop) {
  if(track.keys.size()<2)return {{0,false,AnimationExtrapolation::hold}};
  const double first=track.keys.front().frame,last=track.keys.back().frame,span=last-first;
  if(span<=0)throw std::runtime_error("Animation has a nonpositive repetition period.");
  const auto limit=[&](bool before) {
    const auto mode=before?track.settings.before:track.settings.after;
    if(!repeating(mode))return 0.;
    const auto count=before?track.settings.before_repetitions:track.settings.after_repetitions;
    return count?double(count):std::max(0.,std::ceil(before?(first-start)/span:(end-last)/span));
  };
  const double low=-limit(true),high=limit(false);
  const double a=std::clamp(std::floor((start-first)/span),low,high),b=std::clamp(std::floor((end-first)/span),low,high);
  if(b-a+1>4096)throw std::runtime_error("Animation exceeds 4,096 repeated cycles.");
  std::vector<AnimationCycle> result;
  for(double cycle=a;cycle<=b;++cycle) {
    check(stop);const auto mode=cycle<0?track.settings.before:track.settings.after;
    const bool reverse=cycle!=0 && mode==AnimationExtrapolation::oscillate && std::fmod(std::abs(cycle),2.)==1;
    if(cycle!=0 && mode==AnimationExtrapolation::repeat && track.keys.front().value!=track.keys.back().value)
      throw std::runtime_error("Repeat with an endpoint jump needs timed conversion; use continuous endpoints, Offset Repeat or Oscillate.");
    if(reverse)for(std::size_t i=0;i+1<track.keys.size();++i)
      if(track.keys[i].interpolation==AnimationInterpolation::step && track.keys[i].value!=track.keys[i+1].value)
        throw std::runtime_error("Reversed Step jumps need timed conversion.");
    result.push_back({cycle,reverse,mode});
  }
  return result;
}
Curve extrapolate(Curve source,const AnimationTrack& track,double start,double end,std::stop_token stop) {
  if(source.size()<2)return source;
  const double first=track.keys.front().frame,last=track.keys.back().frame,span=last-first;
  const auto after=std::ranges::upper_bound(source,last,{},&Key::frame);
  if(source.front().frame!=first || after==source.begin() || std::prev(after)->frame!=last)
    throw std::runtime_error("Converted scalar motion lost an authored period boundary.");
  Curve tail;
  if(track.settings.after==AnimationExtrapolation::hold)tail.assign(after,source.end());
  source.erase(after,source.end());
  const auto delta=source.back().value-source.front().value;
  const auto cycles=animation_cycles(track,start,end,stop);
  if(source.size()*cycles.size()+tail.size()+2>kMotionBakeKeyLimit)
    throw std::runtime_error("Expanded scalar repetition exceeds 65,536 keys.");
  Curve result;
  for(const auto& [cycle,reverse,mode]:cycles) {
    check(stop);
    const double offset=cycle!=0 && mode==AnimationExtrapolation::offset_repeat?cycle*delta:0;
    for(std::size_t i=0;i<source.size();++i) {
      auto key=source[reverse?source.size()-1-i:i];
      key.frame=(reverse?first+last-key.frame:key.frame)+cycle*span;key.value+=offset;
      if(reverse && i+1<source.size()) {
        const auto& segment=source[source.size()-2-i];
        if(segment.hold && segment.value!=source[source.size()-1-i].value)
          throw std::runtime_error("Oscillating Step jumps require discontinuous layer conversion.");
        key.out={1-segment.in.x,1-segment.in.y};key.in={1-segment.out.x,1-segment.out.y};key.hold=segment.hold;
      }
      if(!result.empty() && result.back().frame==key.frame)result.back()=key;
      else result.push_back(key);
    }
  }
  if(cycles.back().index>=0)result.insert(result.end(),tail.begin(),tail.end());
  if(start<first && track.settings.before==AnimationExtrapolation::continue_slope)
    result.insert(result.begin(),Key{start,sample(track,start)});
  if(end>last && track.settings.after==AnimationExtrapolation::continue_slope) {
    result.back().hold=false;result.back().out={1./3,1./3};result.back().in={2./3,2./3};
    result.push_back(Key{end,sample(track,end)});
  }
  return result;
}
}
void animation_event_times(const AnimationTrack& track,double start,double end,std::set<double>& result,std::stop_token stop) {
  if(track.keys.empty())return;
  if(track.keys.size()>kMotionBakeKeyLimit)throw std::runtime_error("Animation exceeds 65,536 source keys.");
  const double first=track.keys.front().frame,last=track.keys.back().frame,span=last-first;
  std::vector<double> base;
  for(std::size_t i=0;i<track.keys.size();++i) {
    check(stop);base.push_back(track.keys[i].frame);
    if(i+1<track.keys.size())visit_animation_motion_features(track,i,[&](double frame,bool,bool) {
      if(base.size()>=kMotionBakeKeyLimit)throw std::runtime_error("Animation exceeds the motion-feature budget.");
      base.push_back(frame);
    });
  }
  const auto add=[&](double t) {
    if(t>start && t<end)result.insert(t);
    if(result.size()>kMotionBakeKeyLimit)throw std::runtime_error("Animation exceeds 65,536 temporal events.");
  };
  for(const auto frame:base)if(frame<=last || track.settings.after==AnimationExtrapolation::hold)add(frame);
  for(const auto& [cycle,reverse,mode]:animation_cycles(track,start,end,stop)) {
    if(cycle==0)continue;
    // Post-key Hold tails are not part of the authored repetition period.
    for(const auto t:base)if(t<=last)add(first+cycle*span+(reverse?last-t:t-first));
  }
}
MotionProperty motion_property(Planner& plan,const AnimationTrack* source,double base,double factor,int axis) {
  if(!source)return {fixed(value(base*factor,axis)),0,{base*factor,base*factor}};
  const double start=plan.result.source_start,end=double(plan.result.source_end)+1;
  const auto probes=plan.result.scalar_samples;
  auto track=prepare(plan,*source);const bool sampled=plan.result.scalar_samples!=probes;
  const auto curve=extrapolate(native_curve(track,plan.stop),*source,start,end,plan.stop);
  auto begin=std::ranges::upper_bound(curve,start,{},&Key::frame);
  if(begin!=curve.begin())--begin;
  auto finish=std::ranges::lower_bound(curve,end,{},&Key::frame);
  if(finish!=curve.end())++finish;
  if(std::distance(begin,finish)<=1) {
    const auto v=sample(*source,start)*factor;return {fixed(value(v,axis)),0,{v,v},sampled};
  }
  std::string text="{\"a\":1,\"k\":[";std::size_t count{};
  ScalarRange range{begin->value*factor,begin->value*factor};
  const auto include=[&](double v){range.low=std::min(range.low,v*factor);range.high=std::max(range.high,v*factor);};
  for(auto it=begin;it!=finish;++it) {
    check(plan.stop);if(count++)text+=',';
    include(it->value);
    if(std::next(it)!=finish && !it->hold) {
      const auto delta=std::next(it)->value-it->value;
      // The Bezier control hull encloses every fractional-frame value, including
      // overshoot. It also bounds feature-converted curves and repeated tails.
      include(it->value+it->out.y*delta);include(it->value+it->in.y*delta);
    }
    text+="{\"t\":"+number(plan.result.output_frame(it->frame))+",\"s\":";
    text+=axis?value(it->value*factor,axis):'['+number(it->value*factor)+']';
    if(std::next(it)!=finish) {
      if(it->hold)text+=",\"h\":1";
      else text+=",\"o\":{\"x\":"+number(it->out.x)+",\"y\":"+number(it->out.y)+"},\"i\":{\"x\":"+
          number(it->in.x)+",\"y\":"+number(it->in.y)+'}';
    }
    text+='}';
  }
  return {text+"]}",count,range,sampled};
}
ScalarRange gradient_scalar_events(Planner& plan,const AnimationTrack& source,std::set<double>& events,bool unit_interval,
    GradientScalarCurve* segments,double maximum_span) {
  const double start=plan.range_start(),end=plan.range_end();
  auto track=prepare(plan,source);
  const auto curve=extrapolate(native_curve(track,plan.stop),source,start,end,plan.stop);
  ScalarRange range{std::numeric_limits<double>::infinity(),-std::numeric_limits<double>::infinity()};
  const auto bounded=[&](double value) {return unit_interval?std::clamp(value,0.,1.):value;};
  const auto include=[&](double value) {
    if(!std::isfinite(value))throw std::runtime_error("Non-finite animated gradient scalar.");
    value=bounded(value);range.low=std::min(range.low,value);range.high=std::max(range.high,value);
  };
  for(const auto frame:{start,end}) {
    if(++plan.result.scalar_samples+plan.result.color_samples>kMotionBakeSampleLimit)
      throw std::runtime_error("Lottie exceeds 1,000,000 scalar/color probes; shorten the animation range.");
    include(sample(source,frame));
  }
  const auto add=[&](double frame) {
    if(frame>start && frame<end)events.insert(frame);
    if(events.size()>kMotionBakeKeyLimit)throw std::runtime_error("Animated gradient exceeds 65,536 temporal events.");
  };
  const auto interval=[&](auto&& self,const std::array<Point,4>& p,unsigned depth=0)->void {
    check(plan.stop);if(p[3].x<start || p[0].x>end)return;
    double low=std::numeric_limits<double>::infinity(),high=-std::numeric_limits<double>::infinity();
    for(const auto v:p) {
      if(!std::isfinite(v.x) || !std::isfinite(v.y))throw std::runtime_error("Non-finite animated gradient scalar curve.");
      low=std::min(low,bounded(v.y));high=std::max(high,bounded(v.y));
    }
    // Seed paint fitting by displacement, not clip duration. A cubic control
    // hull catches equal-endpoint excursions and steep/extended-time splines.
    // Only stop offsets clamp to [0,1]; matrix coefficients retain signed values.
    if(high-low>maximum_span || ((p[0].x<start || p[3].x>end) && p[3].x-p[0].x>1e-7)) {
      if(depth>=64)throw std::runtime_error("Animated gradient scalar motion exceeds subdivision precision.");
      const auto mix=[](Point a,Point b){return Point{(a.x+b.x)/2,(a.y+b.y)/2};};
      const auto a=mix(p[0],p[1]),b=mix(p[1],p[2]),c=mix(p[2],p[3]);
      const auto d=mix(a,b),e=mix(b,c),m=mix(d,e);
      // Clipping hulls qualifies the value range, but its near-coincident
      // boundary subdivisions are not motion events. Publishing them can
      // reverse key order in the player's float parser. Seed displacement only.
      if(high-low>maximum_span)add(m.x);
      self(self,{p[0],a,d,m},depth+1);self(self,{m,e,c,p[3]},depth+1);return;
    }
    include(low);include(high);
  };
  const auto segment=[&](const std::array<Point,4>& p) {
    if(segments && p[0].x<end && p[3].x>start)segments->push_back(p);
    interval(interval,p);
  };
  if(segments && start<curve.front().frame) {
    const auto value=curve.front().value;
    segments->push_back({{{start,value},{start,value},{curve.front().frame,value},{curve.front().frame,value}}});
  }
  for(std::size_t i=0;i<curve.size();++i) {
    const auto& a=curve[i];add(a.frame);
    if(a.frame>=start && a.frame<=end)include(a.value);
    if(i+1==curve.size())break;
    const auto& b=curve[i+1];
    if(a.hold) {
      if(segments && a.frame<end && b.frame>start)
        segments->push_back({{{a.frame,a.value},{a.frame,a.value},{b.frame,a.value},{b.frame,a.value}}});
      continue;
    }
    const auto span=b.frame-a.frame,delta=b.value-a.value;
    segment({{{a.frame,a.value},{a.frame+span*a.out.x,a.value+delta*a.out.y},
        {a.frame+span*a.in.x,a.value+delta*a.in.y},{b.frame,b.value}}});
  }
  if(segments && end>curve.back().frame) {
    const auto value=curve.back().value;
    segments->push_back({{{curve.back().frame,value},{curve.back().frame,value},{end,value},{end,value}}});
  }
  return range;
}
} // namespace vecto::application::lottie_detail
