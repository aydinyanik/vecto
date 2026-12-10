#include "lottie_reuse.hpp"
#include "vecto/core/color_animation.hpp"
#include "vecto/core/motion_bake.hpp"
#include <map>
#include <stdexcept>

// Shared discontinuity-event location (LOTTIE-006 Boolean topology, LOTTIE-003
// gradient order/route/spread/space). A located event is a bracket no wider than
// 2^-14 frame; each constant span becomes one time-bounded layer. Source jumps stay
// jumps: nothing is interpolated across an event.
namespace vecto::application::lottie_detail {
namespace {
constexpr double kGridPerFrame=4;
// Event brackets shrink to 2^-14 frame; the swapped layer's hold inside that
// bracket differs from Final output only by the source motion over it.
constexpr double kEventPrecision=1./16384;
constexpr std::size_t kEventBudget=64;
}
std::vector<std::pair<double,double>> locate_lottie_events(Planner& plan,const std::set<double>& knots,double start,
    double end,const std::function<bool(double,double)>& differs,const std::function<bool(double,double)>& jump,
    const std::string& budget) {
  std::set<double> grid{start,end};
  const auto count=std::max<std::size_t>(1,std::size_t(std::ceil((end-start)*kGridPerFrame)));
  for(std::size_t k=0;k<=count;++k)grid.insert(std::lerp(start,end,double(k)/double(count)));
  for(const auto t:knots) {grid.insert(t);grid.insert(std::nextafter(t,start));}
  std::vector<std::pair<double,double>> events;
  const auto add=[&](double lo,double hi) {
    events.emplace_back(lo,hi);
    if(events.size()>kEventBudget)throw std::runtime_error(budget);
  };
  const auto locate=[&](auto&& self,double lo,double hi)->void {
    check(plan.stop);
    if(!differs(lo,hi))return;
    if(hi-lo<=kEventPrecision) {add(lo,hi);return;}
    const double middle=(lo+hi)/2;self(self,lo,middle);self(self,middle,hi);
  };
  for(auto a=grid.begin(),b=std::next(a);b!=grid.end();a=b,++b) {
    // A jump at an authored key (Step) is an event even without a state change
    // that bisection could isolate further.
    if(knots.contains(*b) && *a==std::nextafter(*b,start)) {if(jump(*a,*b))add(*a,*b);continue;}
    locate(locate,*a,*b);
  }
  return events;
}
namespace {
// Discrete ramp state: spread, mapping space, stop order and per-neighbor
// hue routes. A route change above 180 degrees is a branch flip.
struct RampState { std::string extend,space,interpolation;bool longest_hue_route{};std::vector<std::string> order;std::vector<double> routes; };
std::string enum_sample(const AnimationTrack& track,double frame) {
  const auto value=sample_track(track,frame);
  if(!value || !std::holds_alternative<std::string>(*value))throw std::runtime_error("Invalid animated gradient mode sample.");
  return std::get<std::string>(*value);
}
}
void prepare_gradient_events(Planner& plan) {
  const double start=plan.result.source_start,end=double(plan.result.source_end)+1;
  for(const auto& [key,paint]:plan.paint_sources) {
    check(plan.stop);
    if(!gradient_material(paint.entry) || (paint.stops.empty() && paint.offsets.empty() && !paint.extend && !paint.space && !paint.interpolation && !paint.longest_hue_route))continue;
    if(plan.result.rows[plan.row(paint.owner)].status==LottieStatus::blocked)continue;
    try {
      if(plan.topology_sources.contains(paint.owner.text()))
        throw std::runtime_error("Timed gradient events on an event-sampled Boolean result need combined event windows.");
      if(end-start>kMotionBakeFrameLimit)throw std::runtime_error("Animated gradient events exceed the 4,096-frame budget; shorten the export range.");
      // Branch-scoped selective reconversion: an unchanged branch's events, charged as when located.
      if(plan.previous && plan.unchanged.contains(plan.branch_of(paint.owner)))
        if(const auto found=plan.previous->gradient_events.find(key);found!=plan.previous->gradient_events.end() &&
            plan.result.color_samples+plan.result.scalar_samples+found->second.samples<=kMotionBakeSampleLimit) {
          plan.result.color_samples+=found->second.samples;++plan.result.reused_results;plan.result.rows[plan.row(paint.owner)].reused=true;
          if(!found->second.events.empty())plan.gradient_events.emplace(key,found->second.events);
          plan.record->gradient_events.insert(*found);continue;
        }
      const auto charged=plan.result.color_samples;
      std::set<double> knots;
      std::vector<const AnimationTrack*> tracks;
      for(const auto& [id,track]:paint.stops)tracks.push_back(track);
      for(const auto& [id,track]:paint.offsets)tracks.push_back(track);
      for(const auto* track:{paint.extend,paint.space,paint.interpolation,paint.longest_hue_route})if(track)tracks.push_back(track);
      for(const auto* track:tracks)animation_event_times(*track,start,end,knots,plan.stop);
      std::map<double,RampState> cache;
      const auto state=[&](double frame)->const RampState& {
        if(const auto found=cache.find(frame);found!=cache.end())return found->second;
        check(plan.stop);
        if(++plan.result.color_samples+plan.result.scalar_samples>kMotionBakeSampleLimit)
          throw std::runtime_error("Lottie exceeds 1,000,000 scalar/color probes; shorten the animation range.");
        RampState result;
        if(paint.extend)result.extend=enum_sample(*paint.extend,frame);
        if(paint.space)result.space=enum_sample(*paint.space,frame);
        if(paint.interpolation)result.interpolation=enum_sample(*paint.interpolation,frame);
        result.longest_hue_route=paint.entry.material.longest_hue_route;
        if(paint.longest_hue_route) {
          const auto value=sample_track(*paint.longest_hue_route,frame);
          if(!value || !std::holds_alternative<bool>(*value))throw std::runtime_error("Invalid animated gradient hue route.");
          result.longest_hue_route=std::get<bool>(*value);
        }
        auto stops=paint.entry.material.stops;
        for(auto& stop:stops) {
          for(const auto& [id,track]:paint.offsets)if(id==stop.id) {
            const auto value=sample_track(*track,frame);
            if(!value || !std::holds_alternative<double>(*value) || !std::isfinite(std::get<double>(*value)))
              throw std::runtime_error("Invalid animated gradient stop position.");
            stop.offset=std::clamp(std::get<double>(*value),0.,1.);
          }
          for(const auto& [id,track]:paint.stops)if(id==stop.id) {
            const auto value=sample_track(*track,frame);
            if(!value || !std::holds_alternative<Color>(*value))throw std::runtime_error("Invalid animated gradient color sample.");
            stop.color=std::get<Color>(*value);
          }
        }
        std::ranges::sort(stops,[](const auto& a,const auto& b) {return a.offset!=b.offset?a.offset<b.offset:a.id.text()<b.id.text();});
        for(std::size_t i=0;i<stops.size();++i) {
          result.order.push_back(stops[i].id.text());if(!i)continue;
          const auto a=animation_oklch(stops[i-1].color),b=animation_oklch(stops[i].color);
          // Neutral, transparent and coincident neighbors have no hue route.
          result.routes.push_back(stops[i-1].offset==stops[i].offset || a.chroma<1e-6 || b.chroma<1e-6 ||
              stops[i-1].color.alpha==0 || stops[i].color.alpha==0?NAN:color_hue_delta(a.hue,b.hue,
                  result.longest_hue_route?ColorHueRoute::longest:ColorHueRoute::shortest));
        }
        return cache.emplace(frame,std::move(result)).first->second;
      };
      const auto differs=[&](double a,double b) {
        const auto& x=state(a);const auto& y=state(b);
        if(x.extend!=y.extend || x.space!=y.space || x.interpolation!=y.interpolation || x.longest_hue_route!=y.longest_hue_route || x.order!=y.order)return true;
        for(std::size_t i=0;i<x.routes.size();++i)if(std::abs(x.routes[i]-y.routes[i])>180)return true;
        return false;
      };
      auto events=locate_lottie_events(plan,knots,start,end,differs,differs,
          "Animated gradient changes stop order, hue route, spread or mapping space more than 64 times; the timed layer budget stops here.");
      plan.record->gradient_events[key]={events,plan.result.color_samples-charged};
      if(!events.empty())plan.gradient_events.emplace(key,std::move(events));
    } catch(const std::exception& error) {
      check(plan.stop);plan.block(paint.owner,error.what());if(paint.entry.tag)plan.block(*paint.entry.tag,error.what());
    }
  }
}
} // namespace vecto::application::lottie_detail
