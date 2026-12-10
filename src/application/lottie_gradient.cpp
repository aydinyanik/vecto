#include "lottie_internal.hpp"
#include "vecto/core/gradient_color.hpp"
#include "vecto/core/motion_bake.hpp"
#include <limits>
#include <map>
#include <numbers>
#include <stdexcept>

namespace vecto::application::lottie_detail {
AffineTransform gradient_coordinates(const EvaluatedAppearanceEntry& entry) {
  AffineTransform local;
  if(entry.material.mapping_space==MappingSpace::object_bounds) {
    const auto b=entry.mapping_bounds;
    if(b.width<=0 || b.height<=0)throw std::runtime_error("Gradient mapping needs finite, nonzero object bounds.");
    local={1/b.width,0,0,-1/b.height,-b.x/b.width,(b.y+b.height)/b.height};
  } else local=compose(AffineTransform{1,0,0,-1,0,0},entry.mapping_world);
  const auto q=compose(entry.material.mapping_transform,local);
  for(double v:{q.a,q.b,q.c,q.d,q.tx,q.ty})
    if(!std::isfinite(v))throw std::runtime_error("Gradient mapping has non-finite coordinates.");
  return q;
}
bool circular_gradient_coordinates(const AffineTransform& q) {
  const double x=q.a*q.a+q.b*q.b,y=q.c*q.c+q.d*q.d;
  return x>0 && std::abs(x-y)<=1e-10*std::max(x,y) && std::abs(q.a*q.c+q.b*q.d)<=1e-10*std::max(x,y);
}
namespace {
// Spatial gradients must survive lottie-web's 1% positions and 8-bit colors.
// Keep this distinct from the finer temporal solid-color sampling tolerance.
constexpr std::size_t stop_limit=1024;
struct Error { double rgb{},lab{}; };
Error error(Color a,Color b) {
  const auto ac=animation_oklch(a),bc=animation_oklch(b);
  const auto radians=std::numbers::pi/180;
  return {std::max({std::abs(a.red-b.red),std::abs(a.green-b.green),std::abs(a.blue-b.blue)}),
      std::hypot(ac.lightness-bc.lightness,
          ac.chroma*std::cos(ac.hue*radians)-bc.chroma*std::cos(bc.hue*radians),
          ac.chroma*std::sin(ac.hue*radians)-bc.chroma*std::sin(bc.hue*radians))};
}
Color lerp(Color a,Color b,double t) {
  return {std::lerp(a.red,b.red,t),std::lerp(a.green,b.green,t),std::lerp(a.blue,b.blue,t),1.,ColorSpace::srgb};
}
struct Stop { double offset{};Color color; };
struct Ramp {
  Planner& plan;
  Color background;
  double opacity;
  bool composite;
  const std::vector<GradientStop>& source;
  int grid;
  std::vector<Stop> stops;
  BlendColorSpace interpolation{BlendColorSpace::oklch};
  bool longest_hue_route{};
  double rgb_limit{plan.tolerances.color_channel},lab_limit{plan.tolerances.color_oklab};
  Error measured{};
  Color encode(Color color) {
    check(plan.stop);
    if(++plan.result.color_samples+plan.result.scalar_samples>1000000)
      throw std::runtime_error("Lottie exceeds the 1,000,000 property-probe budget.");
    color=color_in_space(color,ColorSpace::linear_srgb);
    if(composite) {
      const double alpha=std::clamp(color.alpha*opacity,0.,1.);
      color.red=std::lerp(background.red,color.red,alpha);
      color.green=std::lerp(background.green,color.green,alpha);
      color.blue=std::lerp(background.blue,color.blue,alpha);
    }
    color=lottie_srgb(color,plan.result);
    color.alpha=1;return color;
  }
  Color sample(double offset) {
    offset=std::clamp(offset,0.,1.);
    const auto upper=std::ranges::upper_bound(source,offset,{},&GradientStop::offset);
    if(upper==source.begin())return encode(source.front().color);
    if(upper==source.end())return encode(source.back().color);
    const auto& lower=*(upper-1);
    const double amount=gradient_stop_blend(*upper,(offset-lower.offset)/(upper->offset-lower.offset));
    return encode(interpolate_gradient_color(lower.color,upper->color,amount,interpolation,longest_hue_route));
  }
  void append(int index,Color color) {
    if(stops.size()>=stop_limit)throw std::runtime_error("Gradient ramp exceeds the 1,024 fitted-stop budget.");
    stops.push_back({index/100.,color});
  }
  void interval(int low,int high,Color ca,Color cb) {
    check(plan.stop);
    Error accepted;double worst{},split=(low+high)/2.;
    const auto probe=[&](double index) {
      const auto actual=sample(index/grid);
      const auto e=error(actual,lerp(ca,cb,(index-low)/(high-low)));
      accepted.rgb=std::max(accepted.rgb,e.rgb);accepted.lab=std::max(accepted.lab,e.lab);
      const auto ratio=std::max(e.rgb/rgb_limit,e.lab/lab_limit);
      if(ratio>worst) {worst=ratio;split=index;}
    };
    // Probe more than the midpoint: opposing hues and SDR clipping can have
    // symmetric excursions and narrow channel plateaus. Include authored kinks.
    for(int i=1;i<16;++i)probe(std::lerp(double(low),double(high),i/16.));
    for(const auto& stop:source)if(stop.offset*grid>low && stop.offset*grid<high)probe(stop.offset*grid);
    if(worst>1) {
      if(high-low<=1)throw std::runtime_error("Gradient cannot meet color tolerance on lottie-web's whole-percent stop grid: OKLab "+
          number(accepted.lab)+", RGB "+number(accepted.rgb*255)+"/255.");
      const int middle=std::clamp(int(std::lround(split)),low+1,high-1);
      const auto color=sample(double(middle)/grid);
      interval(low,middle,ca,color);interval(middle,high,color,cb);return;
    }
    measured.lab=std::max(measured.lab,accepted.lab);measured.rgb=std::max(measured.rgb,accepted.rgb);
    append(high,cb);
  }
  void fit() {
    stops.clear();measured={};
    if(!composite && (opacity!=1 || std::ranges::any_of(source,[](const auto& s){return s.color.alpha!=1;})))
      throw std::runtime_error("Translucent gradient needs a qualified opaque backdrop.");
    append(0,sample(0));int previous{};
    for(std::size_t first=0;first<source.size();) {
      auto last=first;while(last+1<source.size() && source[last+1].offset==source[first].offset)++last;
      if(last>first && source[first].offset>0) {
        const int index=int(std::lround(source[first].offset*grid));
        interval(previous,index,stops.back().color,encode(source[first].color));
        append(index,encode(source[last].color));previous=index;
      }
      first=last+1;
    }
    interval(previous,100,stops.back().color,sample(100./grid));
  }
};
void record(Planner& plan,Error e) {
  plan.result.color_probe_error=std::max(plan.result.color_probe_error,e.lab);
  plan.result.color_channel_probe_error=std::max(plan.result.color_channel_probe_error,e.rgb);
}
std::string values(const std::vector<Stop>& stops) {
  std::string text="[";
  for(const auto& stop:stops) {
    if(text.size()>1)text+=',';
    text+=number(stop.offset)+','+number(stop.color.red)+','+number(stop.color.green)+','+number(stop.color.blue);
  }
  // A constant opacity span protects the right-hand color of hard edges in Skottie.
  return text+",0,1,1,1]";
}
double sample_offset(Planner& plan,const AnimationTrack& track,double frame) {
  check(plan.stop);
  if(++plan.result.scalar_samples+plan.result.color_samples>kMotionBakeSampleLimit)
    throw std::runtime_error("Lottie exceeds 1,000,000 scalar/color probes; shorten the animation range.");
  const auto value=sample_track(track,frame);
  if(!value || !std::holds_alternative<double>(*value) || !std::isfinite(std::get<double>(*value)))
    throw std::runtime_error("Invalid animated gradient stop position.");
  return std::clamp(std::get<double>(*value),0.,1.);
}
std::set<double> prepare_offsets(Planner& plan,const AnimatedPaint& paint,std::vector<GradientStop>& source) {
  // Stop order is constant inside the current (whole-range or timed) window:
  // located order events split layers (prepare_gradient_events), and every
  // sample still rejects a merge/crossing inside the window.
  std::set<double> events;std::unordered_map<std::string,ScalarRange> ranges;
  for(auto& stop:source) {
    ScalarRange range{stop.offset,stop.offset};
    for(const auto& [id,track]:paint.offsets)if(id==stop.id) {
      range=gradient_scalar_events(plan,*track,events,true);
      stop.offset=sample_offset(plan,*track,plan.range_start());
    }
    ranges.emplace(stop.id.text(),range);
  }
  std::ranges::sort(source,[](const auto& a,const auto& b) {
    return a.offset!=b.offset?a.offset<b.offset:a.id.text()<b.id.text();
  });
  // Only constant coincident edges keep a fixed hard-stop correspondence.
  for(std::size_t i=1;i<source.size();++i)if(source[i-1].offset==source[i].offset) {
    const auto a=ranges.at(source[i-1].id.text()),b=ranges.at(source[i].id.text());
    if(a.low!=a.high || b.low!=b.high)
      throw std::runtime_error("Moving coincident gradient stops (a hard edge that splits or travels) need hard-edge correspondence conversion.");
  }
  return events;
}
MotionProperty animate_ramp(Ramp& ramp,const AnimatedPaint& paint,std::vector<GradientStop>& source,std::size_t& count,
    const std::set<double>& events) {
  auto& plan=ramp.plan;
  std::vector<const AnimationTrack*> tracks;
  for(const auto& [id,track]:paint.stops)tracks.push_back(track);
  for(const auto& [id,track]:paint.offsets)tracks.push_back(track);
  if(paint.opacity)tracks.push_back(paint.opacity);
  std::vector<bool> coincident(source.size());
  for(std::size_t i=1;i<source.size();++i)coincident[i]=source[i-1].offset==source[i].offset;
  // One whole-range player-grid layout, with explicit left/right hard edges.
  // Sample canonical colors at these positions: interpolating independently
  // fitted ramps would introduce artificial temporal jumps when their knots move.
  std::vector<std::pair<int,std::optional<std::size_t>>> slots;
  for(int i=0;i<=100;++i) {
    bool hard{};
    if(i>0)for(std::size_t j=0;j+1<source.size();++j)
      if(source[j].offset==source[j+1].offset && std::abs(source[j].offset*ramp.grid-i)<1e-9) {
        auto last=j+1;while(last+1<source.size() && source[last+1].offset==source[j].offset)++last;
        slots.emplace_back(i,j);slots.emplace_back(i,last);hard=true;break;
      }
    if(!hard)slots.emplace_back(i,std::nullopt);
  }
  Error spatial;
  std::map<double,std::vector<double>> routes;
  const auto route_at=[&](double frame) {
    check(plan.stop);
    if(++plan.result.color_samples+plan.result.scalar_samples>kMotionBakeSampleLimit)
      throw std::runtime_error("Lottie exceeds 1,000,000 scalar/color probes; shorten the animation range.");
    const auto color_at=[&](const GradientStop& stop) {
      for(const auto& [id,track]:paint.stops)if(stop.id==id) {
        const auto value=sample_track(*track,frame);
        if(!value || !std::holds_alternative<Color>(*value))throw std::runtime_error("Invalid animated gradient color sample.");
        return std::get<Color>(*value);
      }
      return stop.color;
    };
    std::vector<double> angles;
    for(std::size_t i=1;i<source.size();++i) {
      const auto ca=color_at(source[i-1]),cb=color_at(source[i]);
      const auto a=animation_oklch(ca),b=animation_oklch(cb);
      angles.push_back(source[i-1].offset==source[i].offset || a.chroma<1e-6 || b.chroma<1e-6 ||
          ca.alpha==0 || cb.alpha==0?NAN:color_hue_delta(a.hue,b.hue,ColorHueRoute::shortest));
    }
    return angles;
  };
  const auto qualify_route=[&](auto&& self,double a,double b,const auto& ca,const auto& cb,std::size_t depth=0)->void {
    bool wraps{};for(std::size_t i=0;i<ca.size();++i)wraps|=std::abs(ca[i]-cb[i])>180;
    if(!wraps)return;
    // Distinguish a branch cut from two colors smoothly passing one another.
    // Coarse endpoint deltas alone can differ by >180 without a discontinuity.
    if(b-a<1e-6 || depth>=64)
      throw std::runtime_error("Animated gradient crosses a shortest-hue route boundary; this source ramp discontinuity needs timed event conversion.");
    const auto middle=(a+b)/2;const auto cm=route_at(middle);
    self(self,a,middle,ca,cm,depth+1);self(self,middle,b,cm,cb,depth+1);
  };
  const auto validate_route=[&](double frame) {
    const auto [at,inserted]=routes.emplace(frame,route_at(frame));if(!inserted)return;
    const auto compare=[&](const auto& other) {
      const auto first=other->first<at->first?other:at,last=other->first<at->first?at:other;
      qualify_route(qualify_route,first->first,last->first,first->second,last->second);
    };
    if(at!=routes.begin())compare(std::prev(at));
    if(std::next(at)!=routes.end())compare(std::next(at));
  };
  const auto group_opacity=ramp.opacity;
  ramp.rgb_limit=plan.tolerances.color_channel-plan.tolerances.temporal_color_channel;
  ramp.lab_limit=plan.tolerances.color_oklab-plan.tolerances.temporal_color_oklab;
  const Error prior{plan.result.color_channel_probe_error,plan.result.color_probe_error};
  plan.result.color_probe_error=plan.result.color_channel_probe_error=0;
  try {
    auto result=sampled_color_array_property(plan,tracks,[&](double frame) {
      for(auto& stop:source)for(const auto& [id,track]:paint.offsets)if(stop.id==id)
        stop.offset=sample_offset(plan,*track,frame);
      for(std::size_t i=1;i<source.size();++i)
        if(source[i-1].offset>source[i].offset || (!coincident[i] && source[i-1].offset==source[i].offset))
          throw std::runtime_error("Animated gradient stop positions merge or cross at a sampled time; timed order conversion is required.");
      for(auto& stop:source)for(const auto& [id,track]:paint.stops)if(stop.id==id) {
        const auto value=sample_track(*track,frame);
        if(!value || !std::holds_alternative<Color>(*value))throw std::runtime_error("Invalid animated gradient color sample.");
        stop.color=std::get<Color>(*value);
      }
      auto opacity=paint.entry.opacity;
      if(paint.opacity) {
        const auto value=sample_track(*paint.opacity,frame);
        if(!value || !std::holds_alternative<double>(*value))throw std::runtime_error("Invalid animated gradient opacity sample.");
        opacity=std::clamp(std::get<double>(*value),0.,1.);
      }
      ramp.opacity=opacity*(ramp.composite?group_opacity:1);
      validate_route(frame);ramp.stops.clear();ramp.measured={};
      if(!ramp.composite && (ramp.opacity!=1 || std::ranges::any_of(source,[](const auto& stop){return stop.color.alpha!=1;})))
        throw std::runtime_error("Translucent gradient needs a qualified opaque backdrop.");
      std::vector<Color> colors;colors.reserve(slots.size());
      int previous{};
      for(const auto& [index,exact]:slots) {
        const auto color=exact?ramp.encode(source[*exact].color):ramp.sample(double(index)/ramp.grid);
        if(colors.empty() || index==previous)ramp.append(index,color);
        else ramp.interval(previous,index,colors.back(),color);
        colors.push_back(color);previous=index;
      }
      spatial.rgb=std::max(spatial.rgb,ramp.measured.rgb);spatial.lab=std::max(spatial.lab,ramp.measured.lab);
      return colors;
    },[&](const auto& colors) {
      std::vector<Stop> stops;
      for(std::size_t i=0;i<slots.size();++i)stops.push_back({slots[i].first/100.,colors[i]});
      count=stops.size();return values(stops);
    },events);
    // Conservatively report the sum of spatial and temporal probe envelopes.
    plan.result.color_probe_error+=spatial.lab;plan.result.color_channel_probe_error+=spatial.rgb;
    record(plan,prior);return result;
  } catch(...) {record(plan,prior);throw;}
}
std::string point_property(Point p) {return "{\"a\":0,\"k\":["+number(p.x)+','+number(p.y)+"]}";}
// Repeat/Reflect: Lottie gradients only pad. The painted extent's gradient-coordinate
// range selects whole periods; one padded ramp carries them, with hard edges at
// Repeat restarts and mirrored stop runs for odd Reflect periods.
constexpr int period_limit=50;
struct Periods { std::vector<GradientStop> stops;double first{};int count{1}; };
Periods expand_periods(const std::vector<GradientStop>& ordered,GradientExtendMode mode,const AffineTransform& q,bool radial,Rect bounds) {
  double low=std::numeric_limits<double>::infinity(),high=-low;
  // Linear coordinates are affine and radial distance is convex: rectangle corners bound both.
  for(double x:{bounds.x,bounds.x+bounds.width})for(double y:{bounds.y,bounds.y+bounds.height}) {
    const double u=q.a*x+q.c*y+q.tx,v=q.b*x+q.d*y+q.ty,t=radial?std::hypot(u,v):u;
    low=std::min(low,t);high=std::max(high,t);
  }
  if(radial)low=0;
  if(!std::isfinite(low) || !std::isfinite(high))throw std::runtime_error("Gradient spread needs finite painted bounds.");
  Periods result;result.first=std::floor(low);
  const double count=std::max(1.,std::ceil(high)-result.first);
  const auto name=std::string(mode==GradientExtendMode::repeat?"Repeat":"Reflect");
  if(count>period_limit)
    throw std::runtime_error("Gradient "+name+" spread covers "+number(count)+" periods over the painted extent; more than "+
        std::to_string(period_limit)+" cannot keep whole-percent player stops per period. Enlarge the gradient or use Pad.");
  result.count=int(count);
  std::vector<GradientStop> period;
  if(ordered.front().offset>0)period.push_back({ordered.front().id,0,ordered.front().color});
  period.insert(period.end(),ordered.begin(),ordered.end());
  if(ordered.back().offset<1)period.push_back({ordered.back().id,1,ordered.back().color});
  for(int p=0;p<result.count;++p) {
    const bool reversed=mode==GradientExtendMode::reflect && std::fmod(std::abs(result.first+p),2.)==1;
    for(std::size_t i=0;i<period.size();++i) {
      auto stop=period[reversed?period.size()-1-i:i];
      stop.offset=(p+(reversed?1-stop.offset:stop.offset))/result.count;
      result.stops.push_back(stop);
    }
  }
  if(result.stops.size()>stop_limit)throw std::runtime_error("Gradient "+name+" periods exceed the 1,024 source-stop budget.");
  return result;
}
std::string mode_sample(const AnimationTrack& track,double frame) {
  const auto value=sample_track(track,frame);
  if(!value || !std::holds_alternative<std::string>(*value))throw std::runtime_error("Invalid animated gradient mode sample.");
  return std::get<std::string>(*value);
}
bool near(const AffineTransform& a,const AffineTransform& b) {
  const double scale=std::max({1.,std::abs(a.a),std::abs(a.b),std::abs(a.c),std::abs(a.d),std::abs(a.tx),std::abs(a.ty)});
  return std::abs(a.a-b.a)+std::abs(a.b-b.b)+std::abs(a.c-b.c)+std::abs(a.d-b.d)+std::abs(a.tx-b.tx)+std::abs(a.ty-b.ty)<=1e-9*scale;
}
}
std::string gradient_problem(const Planner& plan,const DrawItem& item,const EvaluatedAppearanceEntry& entry) {
  // Moving World mapping is sampled along the owner's transform chain; the
  // evaluated mapping world must be that chain's world matrix.
  if(entry.material.mapping_space==MappingSpace::world && plan.moves(item.owner) && !near(entry.mapping_world,item.world_matrix))
    return "World-mapped gradient on moving artwork follows a transform other than its owner's; compensation needs that chain.";
  if(!gradient_ramp_window(entry.material).identity())
    return "Gradient Offset/Scale has no Lottie gradient conversion.";
  try {
    const auto q=gradient_coordinates(entry);
    if(entry.material.type==FillMaterialType::linear_gradient) {
      if(q.a*q.a+q.c*q.c<1e-24)return "Linear gradient mapping has a degenerate axis.";
    } else {
      if(!inverse(q))return "Radial gradient mapping must be invertible.";
    }
  } catch(const std::exception& e) {return e.what();}
  return {};
}
GradientPaint gradient_paint(Planner& plan,const Uuid& owner,const EvaluatedAppearanceEntry& entry,Color background,Rect geometry) {
  check(plan.stop);GradientPaint result;
  const auto key=paint_key(owner,entry);
  const auto animated=plan.paint_sources.find(key);
  const AnimatedPaint* paint=animated==plan.paint_sources.end()?nullptr:&animated->second;
  if(plan.gradient_events.contains(key) && !plan.gradient_window)
    throw std::logic_error("Timed gradient events require a time-bounded layer window.");
  // Discrete spread/space tracks are constant inside the current window.
  auto current=entry;
  if(paint && (paint->extend || paint->space || paint->interpolation || paint->longest_hue_route)) {
    const double frame=(plan.range_start()+plan.range_end())/2;
    if(paint->extend) {
      const auto mode=parse_gradient_extend_mode(mode_sample(*paint->extend,frame));
      if(!mode)throw std::runtime_error("Invalid animated gradient spread.");
      current.material.extend=*mode;
    }
    if(paint->space) {
      const auto space=parse_mapping_space(mode_sample(*paint->space,frame));
      if(!space)throw std::runtime_error("Invalid animated gradient mapping space.");
      current.material.mapping_space=*space;
    }
    if(paint->interpolation) {
      const auto space=parse_blend_color_space(mode_sample(*paint->interpolation,frame));
      if(!space)throw std::runtime_error("Invalid animated gradient interpolation.");
      current.material.interpolation=*space;
    }
    if(paint->longest_hue_route) {
      const auto value=sample_track(*paint->longest_hue_route,frame);
      if(!value || !std::holds_alternative<bool>(*value))throw std::runtime_error("Invalid animated gradient hue route.");
      current.material.longest_hue_route=std::get<bool>(*value);
    }
  }
  const bool stroke=current.kind==AppearanceEntryKind::stroke;
  const auto q=gradient_coordinates(current);Point start,end;
  const bool radial=current.material.type==FillMaterialType::radial_gradient;
  if(!radial) {
    // The axis is the covector of q.x, not the inverse image of (1,0).
    // Projecting its normal preserves rotated/sheared object and World mappings.
    const double n=q.a*q.a+q.c*q.c;
    start={-q.tx*q.a/n,-q.tx*q.c/n};end={start.x+q.a/n,start.y+q.c/n};
  } else if(circular_gradient_coordinates(q)) {
    const auto back=inverse(q);if(!back)throw std::runtime_error("Singular radial mapping.");
    start={back->tx,back->ty};end={start.x+1/std::hypot(q.a,q.b),start.y};
  } else {
    // A fill can reuse its exact path in gradient coordinates, then restore the
    // affine mapping with native shape-group transforms. Stroke widths cannot.
    result.coordinates=q;start={};end={1,0};
  }
  const auto affine_stroke=[&] {
    if(stroke && (result.coordinates || !result.warp.empty()))
      throw std::runtime_error("Elliptical or independently scaled radial Stroke gradients need an affine gradient basis that would distort Lottie stroke width; linear and circular radial Stroke gradients convert.");
  };
  affine_stroke();
  const auto& source=paint?paint->entry:entry;
  if(source.material.stops.size()>stop_limit)throw std::runtime_error("Gradient exceeds the 1,024 source-stop budget.");
  for(const auto& stop:source.material.stops)if(!std::isfinite(stop.offset) || stop.offset<0 || stop.offset>1)
    throw std::runtime_error("Gradient stop offsets must be finite and within [0,1].");
  auto ordered=source.material.stops;
  std::set<double> events;
  if(paint && !paint->offsets.empty())events=prepare_offsets(plan,*paint,ordered);
  std::ranges::sort(ordered,[](const auto& a,const auto& b) {
    return a.offset!=b.offset?a.offset<b.offset:a.id.text()<b.id.text();
  });
  const bool animated_ramp=paint && !ordered.empty() && (paint->opacity || !paint->stops.empty() || !paint->offsets.empty());
  const auto world=current.material.mapping_space==MappingSpace::world?world_motion(plan,owner,current.mapping_world):std::nullopt;
  const bool animated_mapping=(paint && !paint->mapping.empty()) || world;
  std::optional<Periods> periods;
  if(current.material.extend!=GradientExtendMode::pad && !ordered.empty()) {
    if(animated_ramp || animated_mapping)
      throw std::runtime_error("Repeat/Reflect spread with animated stops or moving mapping needs a whole-range period plan; static and object-moving spreads convert.");
    auto bounds=geometry;
    if(stroke) {
      const double pad=current.stroke_width*.5*std::max(1.,current.miter_limit);
      bounds={bounds.x-pad,bounds.y-pad,bounds.width+2*pad,bounds.height+2*pad};
    }
    periods=expand_periods(ordered,current.material.extend,q,radial,bounds);ordered=periods->stops;
    const Point d{end.x-start.x,end.y-start.y};
    start={start.x+d.x*periods->first,start.y+d.y*periods->first};end={start.x+d.x*periods->count,start.y+d.y*periods->count};
  }
  // The pinned SVG player rounds stop positions to whole percentages. Fit on
  // that actual grid, extending the axis/radius only when exact hard stops need
  // a different grid or must precede the constant-opacity endpoint in Skottie.
  int grid=100;
  for(;grid>0;--grid) {
    bool representable=true;
    for(std::size_t i=1;i<ordered.size();++i)if(ordered[i-1].offset==ordered[i].offset) {
      const auto p=ordered[i].offset*grid;
      representable&=p<100 && (p==0 || std::round(p)>0) && std::abs(p-std::round(p))<1e-9;
    }
    if(representable)break;
  }
  if(grid==0)throw std::runtime_error("Gradient hard-stop positions cannot be preserved on lottie-web's whole-percent stop grid.");
  const double extent=100./grid;
  end={start.x+(end.x-start.x)*extent,start.y+(end.y-start.y)*extent};
  const auto backdrop=plan.paint_backdrops.find(key);
  const bool composite=backdrop!=plan.paint_backdrops.end();
  Ramp ramp{plan,color_in_space(background,ColorSpace::linear_srgb),composite?backdrop->second:current.opacity,composite,ordered,grid,{}};
  ramp.interpolation=current.material.interpolation;
  ramp.longest_hue_route=current.material.longest_hue_route;
  MotionProperty property;
  if(animated_ramp) {
    property=animate_ramp(ramp,*paint,ordered,result.stops,events);result.keys=property.keys;
  } else if(ordered.empty() || current.opacity==0 || std::ranges::none_of(ordered,[](const auto& s){return s.color.alpha>0;})) {
    result.opacity=0;ramp.append(0,Color{0,0,0,255});ramp.append(100,Color{0,0,0,255});
  } else {
    ramp.fit();
  }
  // Keep a constant opacity span beyond coincident color stops. Skottie's
  // color-only stop merger otherwise loses the right-hand color at a hard edge.
  // The equivalent extended axis/radius also preserves endpoint hard edges.
  if(property.json.empty()) {
    result.stops=ramp.stops.size();property.json="{\"a\":0,\"k\":"+values(ramp.stops)+'}';record(plan,ramp.measured);
  }
  std::array<MotionProperty,2> axis{MotionProperty{point_property(start)},MotionProperty{point_property(end)}};
  if(animated_mapping) {
    auto moving=paint?*paint:AnimatedPaint{owner,current};
    moving.entry.material.mapping_space=current.material.mapping_space;moving.entry.material.extend=current.material.extend;
    moving.entry.material.interpolation=current.material.interpolation;
    moving.entry.material.longest_hue_route=current.material.longest_hue_route;
    auto mapping=gradient_mapping(plan,moving,extent,result.coordinates,world?&*world:nullptr);axis=std::move(mapping.axis);
    if(!mapping.scales[0].json.empty()) {
      result.warp=transform({},{1,1},0,1,true,{},mapping.scales[0].json,mapping.rotations[0].json);
      result.compensation=transform({},{1,1},0,1,true,{},mapping.scales[1].json,mapping.rotations[1].json);
      result.keys+=mapping.scales[0].keys+mapping.scales[1].keys+mapping.rotations[0].keys+mapping.rotations[1].keys;
      result.oriented_mapping=!mapping.rotations[0].json.empty();
      if(mapping.aspect!=1) {
        result.warp_inner=transform({},{1/mapping.aspect,1},0,1,true);
        result.compensation_outer=transform({},{mapping.aspect,1},0,1,true);
      }
    }
    affine_stroke();
    result.keys+=axis[0].keys+axis[1].keys;result.animated_mapping=true;result.world_motion=bool(world);
  }
  if(periods)result.periods=periods->count;
  result.json="\"t\":"+std::to_string(radial?2:1)+",\"s\":"+axis[0].json+",\"e\":"+axis[1].json+
      ",\"g\":{\"p\":"+std::to_string(result.stops)+",\"k\":"+property.json+'}';
  if(radial)result.json+=",\"h\":{\"a\":0,\"k\":0},\"a\":{\"a\":0,\"k\":0}";
  return result;
}
} // namespace vecto::application::lottie_detail
