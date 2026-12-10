#include "vecto/core/recording_motion.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
double time_of(const RecordingMotionPoint& p) { return p.input.microseconds / 1000000.; }
Point raw(const RecordingInput& p) { return {double(p.x), double(p.y)}; }
Point mix(Point a, Point b, double t) { return {std::lerp(a.x,b.x,t), std::lerp(a.y,b.y,t)}; }
bool captured(const RecordingInput& p) { return p.status == RecordingInputStatus::captured; }
bool connected(const RecordingInput& a, const RecordingInput& b) {
  return captured(a) && captured(b) && recording_same_mapping(a,b) &&
      b.microseconds >= a.microseconds && b.microseconds-a.microseconds <= 250000;
}
// Integral of the piecewise-linear trajectory: time weighting is independent of
// pointer polling density. Symmetric windows leave constant velocity unshifted.
struct Integral final {
  const std::vector<RecordingMotionPoint>& points;
  std::size_t first, last;
  std::vector<Point> sums;
  Integral(const std::vector<RecordingMotionPoint>& p, std::size_t a, std::size_t b)
      : points(p), first(a), last(b), sums(b-a+1) {
    for (auto i=a+1; i<=b; ++i) {
      const double dt=time_of(p[i])-time_of(p[i-1]);
      sums[i-a]={sums[i-a-1].x+(p[i-1].clean.x+p[i].clean.x)*dt*.5,
          sums[i-a-1].y+(p[i-1].clean.y+p[i].clean.y)*dt*.5};
    }
  }
  Point at(double t) const {
    const auto begin=points.begin()+first, end=points.begin()+last+1;
    const auto it=std::upper_bound(begin,end,t,[](double v,const auto& p){return v<time_of(p);});
    if (it==begin) return {};
    if (it==end) return sums.back();
    const auto i=std::size_t(it-points.begin()-1);
    const double dt=t-time_of(points[i]), span=time_of(points[i+1])-time_of(points[i]);
    const auto q=mix(points[i].clean,points[i+1].clean,span>0 ? dt/span : 0);
    return {sums[i-first].x+(points[i].clean.x+q.x)*dt*.5,
        sums[i-first].y+(points[i].clean.y+q.y)*dt*.5};
  }
};
void mark_corners(std::vector<RecordingMotionPoint>& p, double radius) {
  // Compare directions over real elapsed time, rather than adjacent noisy ticks.
  for (std::size_t i=1;i+1<p.size();++i) {
    if (!captured(p[i].input)) continue;
    const auto t=time_of(p[i]);
    auto a=i,b=i;
    while(a>0 && time_of(p[a])>t-.08 && !p[a].break_before) --a;
    while(b+1<p.size() && time_of(p[b])<t+.08 && !p[b+1].break_before) ++b;
    if (a==i || b==i) continue;
    const auto x=raw(p[a].input), y=raw(p[i].input), z=raw(p[b].input);
    const double ux=y.x-x.x,uy=y.y-x.y,vx=z.x-y.x,vy=z.y-y.y;
    const double u=std::hypot(ux,uy),v=std::hypot(vx,vy);
    if (std::min(u,v)>std::max(2.,std::min(radius*1.5,5.)) && (ux*vx+uy*vy)<.6*u*v) p[i].anchor=true;
  }
}
void boundary(std::vector<RecordingMotionPoint>& p, double seconds) {
  if (p.empty() || seconds<time_of(p.front()) || seconds>time_of(p.back())) return;
  const auto us=std::uint64_t(std::llround(seconds*1000000.));
  auto at=std::lower_bound(p.begin(),p.end(),us,[](const auto& a,auto t){return a.input.microseconds<t;});
  if (at!=p.end() && at->input.microseconds==us) {
    at->boundary_only=!at->anchor; at->anchor=true; return;
  }
  if (at==p.begin() || at==p.end()) return;
  auto point=*(at-1); point.input.microseconds=us; point.input.id=0;
  point.input.kind=RecordingInputKind::boundary; point.input.button=0;
  point.clean=raw(point.input); point.anchor=true; point.break_before=false; point.boundary_only=true;
  if (!connected((at-1)->input,at->input)) point.break_before=true;
  p.insert(at,point);
}
void filter(std::vector<RecordingMotionPoint>& points, const RecordingCleanup& cleanup,
            RecordingCleanupKind kind, double first, double last) {
  const bool jitter=kind==RecordingCleanupKind::jitter;
  const double half=jitter ? .06 : cleanup.smooth_window*.5;
  const double strength=jitter ? cleanup.jitter_strength : cleanup.smooth_strength;
  if (!strength || !(jitter ? cleanup.jitter_enabled : cleanup.smooth_enabled)) return;
  auto output=points;
  for (std::size_t a=0; a<points.size();) {
    auto b=a;
    while (b+1<points.size() && !points[b+1].break_before) {
      ++b; if (points[b].anchor && !points[b].boundary_only) break;
    }
    if (b>a && captured(points[a].input)) {
      const Integral integral(points,a,b);
      for (auto i=a+1;i<b;++i) {
        const double t=time_of(points[i]);
        if (points[i].anchor || t<=first || t>=last) continue;
        const double h=std::min({half,t-time_of(points[a]),time_of(points[b])-t});
        if (h<=1e-9) continue;
        const auto lo=integral.at(t-h),hi=integral.at(t+h);
        const Point average{(hi.x-lo.x)/(2*h),(hi.y-lo.y)/(2*h)};
        const double delta=std::hypot(average.x-points[i].clean.x,average.y-points[i].clean.y);
        const double blend=jitter && delta>cleanup.jitter_radius
            ? strength*cleanup.jitter_radius/delta : strength;
        const double boundary_blend=std::clamp(std::min(t-first,last-t)/half,0.,1.);
        output[i].clean=mix(points[i].clean,average,blend*boundary_blend);
      }
    }
    a=b>a ? b : a+1;
  }
  points=std::move(output);
}
} // namespace

bool recording_same_mapping(const RecordingInput& a,const RecordingInput& b) {
  return a.mapping_revision==b.mapping_revision && a.origin_x==b.origin_x && a.origin_y==b.origin_y &&
      a.width==b.width && a.height==b.height;
}
Point recording_video_point(const RecordingInput& p,Point desktop,double width,double height) {
  return {(desktop.x-p.origin_x)*width/p.width-width*.5,
      (desktop.y-p.origin_y)*height/p.height-height*.5};
}
std::optional<RecordingMotionPoint> RecordingMotion::at(double seconds) const {
  if (!error.empty() || points.empty() || !std::isfinite(seconds)) return {};
  const auto it=std::upper_bound(points.begin(),points.end(),seconds+1e-10,
      [](double t,const auto& p){return t<time_of(p);});
  if (it==points.begin()) return {};
  auto result=*(it-1);
  if (!captured(result.input)) return {};
  if (it!=points.end() && !it->break_before && time_of(*it)>time_of(result))
    result.clean=mix(result.clean,it->clean,std::clamp((seconds-time_of(result))/(time_of(*it)-time_of(result)),0.,1.));
  return result;
}
std::shared_ptr<const RecordingMotion> RecordingMotionCache::evaluate(
    std::shared_ptr<const RecordingInputSource> source,const RecordingCleanup& cleanup,
    double seconds,double clip_first,double clip_last) {
  const double tile=std::floor(seconds);
  if (result_ && source_==source && cleanup_==cleanup && tile_==tile && first_==clip_first && last_==clip_last) return result_;
  source_=source; cleanup_=cleanup; tile_=tile; first_=clip_first; last_=clip_last;
  auto result=std::make_shared<RecordingMotion>(); result_=result;
  if (!source || !std::isfinite(seconds) || seconds<0 || !valid_recording_cleanup(cleanup)) {
    result->error="Invalid recording motion request"; return result;
  }
  // The halo covers both passes plus corner detection, even across a trim. No
  // dependency on previous playback requests, sampling cadence or view quality.
  const double halo=.06+cleanup.smooth_window*.5+.1;
  auto input=source->window(std::max(0.,tile-halo),tile+1+halo);
  result->error=std::move(input.error);
  if (!result->error.empty()) return result;
  for (const auto& p:input.samples) {
    const bool split=result->points.empty() || !connected(result->points.back().input,p);
    const bool pin=std::binary_search(cleanup.pins.begin(),cleanup.pins.end(),p.id);
    if (split && !result->points.empty()) result->points.back().anchor=true;
    result->points.push_back({p,raw(p),pin || split || p.kind!=RecordingInputKind::pointer,split});
  }
  if (result->points.empty()) return result;
  result->points.back().anchor=true;
  boundary(result->points,clip_first); boundary(result->points,clip_last);
  double first=clip_first,last=clip_last;
  if (cleanup.range) {
    first=std::max(first,cleanup.range->first); last=std::min(last,cleanup.range->last);
    boundary(result->points,first); boundary(result->points,last);
  }
  mark_corners(result->points,recording_has_operation(cleanup,RecordingCleanupKind::jitter) ? cleanup.jitter_radius : 0);
  if (cleanup.enabled) for (auto kind:cleanup.order) filter(result->points,cleanup,kind,first,last);
  return result;
}
} // namespace vecto::core
