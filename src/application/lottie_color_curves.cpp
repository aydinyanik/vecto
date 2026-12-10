#include "lottie_internal.hpp"
#include "vecto/core/color_animation.hpp"
#include "vecto/core/motion_bake.hpp"
#include <limits>
#include <numbers>
#include <set>
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
template<class T> struct SampleKey { double frame{};T value;bool hold{}; };
struct Error { double rgb{},lab{}; };
Error error(Color a,Color b) {
  const auto x=animation_oklch(a),y=animation_oklch(b);
  const auto radians=std::numbers::pi/180;
  return {std::max({std::abs(a.red-b.red),std::abs(a.green-b.green),std::abs(a.blue-b.blue)}),
      std::hypot(x.lightness-y.lightness,x.chroma*std::cos(x.hue*radians)-y.chroma*std::cos(y.hue*radians),
          x.chroma*std::sin(x.hue*radians)-y.chroma*std::sin(y.hue*radians))};
}
Color lerp(Color a,Color b,double t) { return {std::lerp(a.red,b.red,t),std::lerp(a.green,b.green,t),std::lerp(a.blue,b.blue,t),1.,ColorSpace::srgb}; }
Error error(const std::vector<Color>& a,const std::vector<Color>& b) {
  if(a.size()!=b.size())throw std::runtime_error("Animated gradient requires a fixed whole-range stop layout.");
  Error result;
  for(std::size_t i=0;i<a.size();++i) {
    const auto e=error(a[i],b[i]);result.rgb=std::max(result.rgb,e.rgb);result.lab=std::max(result.lab,e.lab);
  }
  return result;
}
std::vector<Color> lerp(const std::vector<Color>& a,const std::vector<Color>& b,double t) {
  auto result=a;
  for(std::size_t i=0;i<a.size();++i)result[i]=lerp(a[i],b[i],t);
  return result;
}
bool finite(Color color) {return std::isfinite(color.red) && std::isfinite(color.green) && std::isfinite(color.blue);}
bool finite(const std::vector<Color>& colors) {return !colors.empty() && std::ranges::all_of(colors,[](Color c){return finite(c);});}
struct ColorMetric {
  double rgb_tolerance,lab_tolerance;
  template<class T> Error operator()(const T& a,const T& b) const {return error(a,b);}
  double ratio(Error e) const {return std::max(e.rgb/rgb_tolerance,e.lab/lab_tolerance);}
  bool jump(Error e) const {return e.rgb>rgb_tolerance/8;}
  static bool equal(Error e) {return e.rgb<=1e-10;}
  static void include(Error& a,Error b) {a.rgb=std::max(a.rgb,b.rgb);a.lab=std::max(a.lab,b.lab);}
  static void record(Planner& plan,Error e) {
    plan.result.color_probe_error=std::max(plan.result.color_probe_error,e.lab);
    plan.result.color_channel_probe_error=std::max(plan.result.color_channel_probe_error,e.rgb);
  }
  static void count(Planner& plan) {++plan.result.color_samples;}
};
GradientAxis lerp(GradientAxis a,GradientAxis b,double t) {
  return {{std::lerp(a.start.x,b.start.x,t),std::lerp(a.start.y,b.start.y,t)},
      {std::lerp(a.end.x,b.end.x,t),std::lerp(a.end.y,b.end.y,t)}};
}
bool finite(GradientAxis axis) {
  return std::isfinite(axis.start.x) && std::isfinite(axis.start.y) && std::isfinite(axis.end.x) && std::isfinite(axis.end.y);
}
struct AxisMetric {
  struct Error {double coordinate{},pixel{};};
  Rect bounds;
  double extent,pixels_per_unit;
  bool radial{};
  double coordinate_tolerance,pixel_tolerance;
  Error operator()(GradientAxis a,GradientAxis b) const {
    if(radial) {
      const double ra=std::hypot(a.end.x-a.start.x,a.end.y-a.start.y),rb=std::hypot(b.end.x-b.start.x,b.end.y-b.start.y);
      if(ra<=1e-12 || rb<=1e-12)return {std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity()};
      double reach{};
      for(double x:{bounds.x,bounds.x+bounds.width})for(double y:{bounds.y,bounds.y+bounds.height})
        reach=std::max(reach,std::hypot(x-a.start.x,y-a.start.y));
      // Reverse triangle inequality bounds the radial-coordinate difference
      // everywhere in the rectangle, including the centers and hard-stop rings.
      const double worst=extent*(std::hypot(a.start.x-b.start.x,a.start.y-b.start.y)/rb+reach*std::abs(1/ra-1/rb));
      return {worst,worst/extent*ra*pixels_per_unit};
    }
    const auto coordinate=[](GradientAxis axis,Point p) {
      const double x=axis.end.x-axis.start.x,y=axis.end.y-axis.start.y,n=x*x+y*y;
      return n>1e-24?((p.x-axis.start.x)*x+(p.y-axis.start.y)*y)/n:std::numeric_limits<double>::infinity();
    };
    double worst{};
    // The difference between two linear coordinate fields is affine. Its extrema
    // on the painted bounds occur at the corners, even for skewed/rotated axes.
    for(double x:{bounds.x,bounds.x+bounds.width})for(double y:{bounds.y,bounds.y+bounds.height}) {
      const double delta=std::abs(coordinate(a,{x,y})-coordinate(b,{x,y}))*extent;
      if(!std::isfinite(delta))return {std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity()};
      worst=std::max(worst,delta);
    }
    return {worst,worst/extent*std::hypot(a.end.x-a.start.x,a.end.y-a.start.y)*pixels_per_unit};
  }
  double ratio(Error e) const {return std::max(e.coordinate/coordinate_tolerance,e.pixel/pixel_tolerance);}
  bool jump(Error e) const {return ratio(e)>1./8;}
  static bool equal(Error e) {return e.coordinate<=1e-12 && e.pixel<=1e-10;}
  static void include(Error& a,Error b) {a.coordinate=std::max(a.coordinate,b.coordinate);a.pixel=std::max(a.pixel,b.pixel);}
  static void record(Planner& plan,Error e) {
    plan.result.mapping_coordinate_probe_error=std::max(plan.result.mapping_coordinate_probe_error,e.coordinate);
    plan.result.mapping_pixel_probe_error=std::max(plan.result.mapping_pixel_probe_error,e.pixel);
  }
  static void count(Planner& plan) {++plan.result.scalar_samples;}
};
GradientWarp lerp(GradientWarp a,GradientWarp b,double t) {
  const auto point=[&](Point x,Point y){return Point{std::lerp(x.x,y.x,t),std::lerp(x.y,y.y,t)};};
  return {lerp(a.axis,b.axis,t),point(a.restore,b.restore),point(a.compensation,b.compensation),
      std::lerp(a.rotation,b.rotation,t),a.aspect};
}
bool finite(GradientWarp warp) {
  const auto scale=[](Point p){return std::isfinite(p.x) && std::isfinite(p.y) && p.x>0 && p.y>0;};
  return finite(warp.axis) && scale(warp.restore) && scale(warp.compensation) &&
      std::isfinite(warp.rotation) && std::isfinite(warp.aspect) && std::abs(warp.aspect)>1e-12;
}
struct WarpMetric : AxisMetric {
  static AffineTransform mapping(GradientWarp warp) {
    const double angle=warp.rotation*std::numbers::pi/180,c=std::cos(angle),s=std::sin(angle);
    // Inverse of R * S * diag(1/aspect,1), the actual native paint transform.
    return {warp.aspect*c/warp.restore.x,-s/warp.restore.y,warp.aspect*s/warp.restore.x,c/warp.restore.y,0,0};
  }
  static AffineTransform outline(GradientWarp warp) {
    const double angle=warp.rotation*std::numbers::pi/180,c=std::cos(angle),s=std::sin(angle);
    const AffineTransform restore{c*warp.restore.x/warp.aspect,s*warp.restore.x/warp.aspect,-s*warp.restore.y,c*warp.restore.y,0,0};
    const AffineTransform compensation{warp.aspect*c*warp.compensation.x,-s*warp.compensation.x,
        warp.aspect*s*warp.compensation.y,c*warp.compensation.y,0,0};
    return compose(restore,compensation);
  }
  Error operator()(GradientWarp a,GradientWarp b) const {
    const double ra=std::hypot(a.axis.end.x-a.axis.start.x,a.axis.end.y-a.axis.start.y);
    const double rb=std::hypot(b.axis.end.x-b.axis.start.x,b.axis.end.y-b.axis.start.y);
    if(!finite(a) || !finite(b) || ra<=1e-12 || rb<=1e-12)
      return {std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity()};
    double coordinate{},geometry{};const auto ma=mapping(a),mb=mapping(b),path=outline(b);
    for(double x:{bounds.x,bounds.x+bounds.width})for(double y:{bounds.y,bounds.y+bounds.height}) {
      // Reverse triangle inequality: the difference of the radial vectors is
      // affine, so its corner norm bounds coordinate error throughout the path.
      const double dx=(ma.a*x+ma.c*y-a.axis.start.x)/ra-(mb.a*x+mb.c*y-b.axis.start.x)/rb;
      const double dy=(ma.b*x+ma.d*y-a.axis.start.y)/ra-(mb.b*x+mb.d*y-b.axis.start.y)/rb;
      coordinate=std::max(coordinate,extent*std::hypot(dx,dy));
      // Interpolated reciprocal scales are not exact inverses. Fit their product
      // jointly with the paint, bounding the actual outline displacement too.
      geometry=std::max(geometry,std::hypot((path.a-1)*x+path.c*y,path.b*x+(path.d-1)*y));
    }
    const double displacement=coordinate/extent*ra*std::max(a.restore.x,a.restore.y)*std::max(1.,1/std::abs(a.aspect));
    return {coordinate,std::max(displacement,geometry)*pixels_per_unit};
  }
};
template<class T,class Metric> struct Fit {
  Planner& plan;
  const std::function<T(double)>& evaluate;
  double probes_per_frame;
  Metric metric;
  std::vector<SampleKey<T>> keys;
  T sample(double frame) {
    check(plan.stop);
    metric.count(plan);
    if(plan.result.color_samples+plan.result.scalar_samples>kMotionBakeSampleLimit)
      throw std::runtime_error("Lottie exceeds 1,000,000 scalar/color probes; shorten the animation range.");
    const auto color=evaluate(frame);
    if(!finite(color))
      throw std::runtime_error("Non-finite animated paint sample.");
    return color;
  }
  void interval(double a,double b,const T& ca,const T& cb,std::size_t depth=0) {
    if(depth>=64 || keys.size()>=65536)throw std::runtime_error("Animated paint fitting exhausted its depth/key budget.");
    const auto left=sample(std::nextafter(b,a));
    const bool jump=metric.jump(metric(left,cb));
    const auto count=std::max(8.,std::ceil((b-a)*probes_per_frame));
    double worst{},at=(a+b)/2;auto accepted=metric(left,jump?ca:cb);
    bool constant=true;
    for(double i=1;i<count;++i) {
      const auto t=i/count,frame=std::lerp(a,b,t);const auto actual=sample(frame);
      constant&=metric.equal(metric(actual,ca));
      const auto e=metric(actual,jump?ca:lerp(ca,cb,t));
      const double ratio=metric.ratio(e);
      if(ratio>worst) {worst=ratio;at=frame;}
      metric.include(accepted,e);
    }
    // A continuous companion approaches a Step's left limit through fitted segments,
    // then a tolerance-bounded hold changes at the exact authored event time.
    worst=std::max(worst,metric.ratio(accepted));
    if(worst>1) {
      if(at-a<1e-6 || b-at<1e-6)throw std::runtime_error("Animated paint changes below the supported key-time resolution.");
      const auto split=sample(at);
      interval(a,at,ca,split,depth+1);interval(at,b,split,cb,depth+1);return;
    }
    keys.push_back({a,ca,jump || (constant && metric.equal(metric(ca,cb)))});
    metric.record(plan,accepted);
  }
};
std::string vector(Color color) {return '['+number(color.red)+','+number(color.green)+','+number(color.blue)+",1]";}
template<class T,class Metric> std::vector<SampleKey<T>> fitted_keys(Planner& plan,const std::vector<const AnimationTrack*>& tracks,
    const std::function<T(double)>& sample,Metric metric,double probes_per_frame,std::set<double> events={}) {
  // A timed gradient window fits only its own span (LOTTIE-003 events).
  const double start=plan.range_start(),end=plan.range_end();
  if(end-start>kMotionBakeFrameLimit)throw std::runtime_error("Animated paint exceeds the 4,096-frame fitting budget.");
  std::erase_if(events,[&](double t){return t<start || t>end;});
  events.insert(start);events.insert(end);
  for(const auto* track:tracks)animation_event_times(*track,start,end,events,plan.stop);
  Fit<T,Metric> fit{plan,sample,probes_per_frame,metric,{}};
  auto a=events.begin();auto ca=fit.sample(*a);
  for(auto b=std::next(a);b!=events.end();a=b,++b) {
    const auto cb=fit.sample(*b);fit.interval(*a,*b,ca,cb);ca=cb;
  }
  fit.keys.push_back({end,ca});
  for(std::size_t i=1;i+1<fit.keys.size();) {
    if(fit.keys[i-1].hold && fit.keys[i].hold && metric.equal(metric(fit.keys[i-1].value,fit.keys[i].value)))
      fit.keys.erase(fit.keys.begin()+static_cast<std::ptrdiff_t>(i));
    else ++i;
  }
  return fit.keys;
}
template<class T,class Serialize,class Equal> MotionProperty property(Planner& plan,const std::vector<SampleKey<T>>& keys,
    Serialize serialize,Equal equal) {
  if(std::ranges::all_of(keys,[&](const auto& key){return equal(key.value,keys.front().value);}))
    return {"{\"a\":0,\"k\":"+serialize(keys.front().value)+'}'};
  std::string text="{\"a\":1,\"k\":[";
  for(std::size_t i=0;i<keys.size();++i) {
    if(i)text+=',';const auto& key=keys[i];
    check(plan.stop);
    text+="{\"t\":"+number(plan.result.output_frame(key.frame))+",\"s\":"+serialize(key.value);
    if(i+1<keys.size())text+=key.hold?",\"h\":1":",\"o\":{\"x\":0.333333333333333,\"y\":0.333333333333333},\"i\":{\"x\":0.666666666666667,\"y\":0.666666666666667}";
    text+='}';
    if(text.size()>max_json_bytes)throw std::runtime_error("Animated paint exceeds the 64 MiB candidate budget.");
  }
  return {text+"]}",keys.size()};
}
}
MotionProperty sampled_color_property(Planner& plan,const std::vector<const AnimationTrack*>& tracks,
    const std::function<Color(double)>& sample) {
  return property(plan,fitted_keys(plan,tracks,sample,
      ColorMetric{plan.tolerances.temporal_color_channel,plan.tolerances.temporal_color_oklab},64),vector,
      [](Color a,Color b){return ColorMetric::equal(error(a,b));});
}
MotionProperty sampled_color_array_property(Planner& plan,const std::vector<const AnimationTrack*>& tracks,
    const std::function<std::vector<Color>(double)>& sample,
    const std::function<std::string(const std::vector<Color>&)>& serialize,const std::set<double>& events) {
  // Color keys are bounded OKLCH arcs. Scalar companion procedures contribute
  // explicit motion-feature events; adapt within each event span, independent
  // of its duration. Every sample also performs the gradient's spatial fit.
  return property(plan,fitted_keys(plan,tracks,sample,
      ColorMetric{plan.tolerances.temporal_color_channel,plan.tolerances.temporal_color_oklab},0,events),serialize,
      [](const auto& a,const auto& b){return ColorMetric::equal(error(a,b));});
}
std::array<MotionProperty,2> sampled_gradient_axis(Planner& plan,const std::vector<const AnimationTrack*>& tracks,
    const std::function<GradientAxis(double)>& sample,Rect bounds,double extent,double pixels_per_unit,bool radial,
    const std::set<double>& events) {
  const auto keys=fitted_keys(plan,tracks,sample,AxisMetric{bounds,extent,pixels_per_unit,radial,
      plan.tolerances.mapping_coordinate,plan.tolerances.mapping_pixels},64,events);
  const auto point=[](Point p){return '['+number(p.x)+','+number(p.y)+']';};
  std::array<MotionProperty,2> result;
  for(std::size_t i=0;i<2;++i) {
    const auto select=[&](GradientAxis axis){return i?axis.end:axis.start;};
    result[i]=property(plan,keys,[&](GradientAxis axis){return point(select(axis));},[&](GradientAxis a,GradientAxis b) {
      const auto x=select(a),y=select(b);return std::hypot(x.x-y.x,x.y-y.y)<=1e-10;
    });
  }
  return result;
}
GradientMapping sampled_gradient_warp(Planner& plan,const std::vector<const AnimationTrack*>& tracks,
    const std::function<GradientWarp(double)>& sample,Rect bounds,double extent,double pixels_per_unit,
    const std::set<double>& events) {
  const auto keys=fitted_keys(plan,tracks,sample,WarpMetric{{bounds,extent,pixels_per_unit,true,
      plan.tolerances.mapping_coordinate,plan.tolerances.mapping_pixels}},64,events);
  GradientMapping result;
  result.aspect=keys.front().value.aspect;
  for(std::size_t i=0;i<4;++i) {
    const auto select=[&](const GradientWarp& warp) {
      return i==0?warp.axis.start:i==1?warp.axis.end:i==2?warp.restore:warp.compensation;
    };
    auto& target=i<2?result.axis[i]:result.scales[i-2];
    target=property(plan,keys,[&](const GradientWarp& warp) {
      const auto p=select(warp);const double factor=i<2?1:100;
      return '['+number(p.x*factor)+','+number(p.y*factor)+']';
    },[&](const GradientWarp& a,const GradientWarp& b){return select(a)==select(b);});
  }
  if(result.aspect!=1 || std::ranges::any_of(keys,[](const auto& key){return key.value.rotation!=0;})) {
    for(std::size_t i=0;i<2;++i) {
      const double sign=i?-1:1;
      if(std::ranges::all_of(keys,[&](const auto& key){return std::abs(key.value.rotation-keys.front().value.rotation)<=1e-10;}))
        result.rotations[i].json="{\"a\":0,\"k\":"+number(sign*keys.front().value.rotation)+'}';
      else result.rotations[i]=property(plan,keys,[&](const GradientWarp& warp){return '['+number(sign*warp.rotation)+']';},
          [](const GradientWarp&,const GradientWarp&){return false;});
    }
  }
  return result;
}
} // namespace vecto::application::lottie_detail
