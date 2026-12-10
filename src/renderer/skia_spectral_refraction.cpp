#include "skia_spectral_refraction.hpp"
#include "skia_spectral_boundary.hpp"
#include "spectral_refraction_compute.hpp"
#include "skia_render_caches.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <numeric>
#include <numbers>

namespace vecto::renderer {
namespace {
using spectral::Vec2;
using spectral::Curve;
using spectral::Frame;
constexpr auto no_neighbor = std::numeric_limits<std::uint32_t>::max();

bool smooth_join(Vec2 a, Vec2 b) {
  const double lengths = std::hypot(a.x, a.y) * std::hypot(b.x, b.y);
  return lengths > 1.0e-20 && (double(a.x)*b.x + double(a.y)*b.y) / lengths > 0.9999;
}
Vec2 subtract(Vec2 a, Vec2 b) { return {a.x-b.x, a.y-b.y}; }

template<class Map>
void append_curves(Frame& frame, const SkPath& path, Map&& map) {
  core::Point cursor{}, start{};
  std::size_t first = 0;
  std::uint32_t contour = 1;
  const auto add = [&](core::Point a, core::Point b, core::Point end) {
    frame.curves.push_back({map(cursor), map(a), map(b), map(end), {contour, no_neighbor, no_neighbor, 0}});
    cursor = end;
  };
  const auto line = [&](core::Point end) {
    if (cursor == end) return;
    add({std::lerp(cursor.x,end.x,1.0/3),std::lerp(cursor.y,end.y,1.0/3)},
        {std::lerp(cursor.x,end.x,2.0/3),std::lerp(cursor.y,end.y,2.0/3)}, end);
  };
  const auto close = [&] {
    if (frame.curves.size() == first) return;
    line(start);
    const auto last = frame.curves.size();
    for (auto i=first; i<last; ++i) {
      const auto next = i+1 == last ? first : i+1;
      auto& a = frame.curves[i]; auto& b = frame.curves[next];
      if (smooth_join(subtract(a.p3,a.p2),subtract(b.p1,b.p0))) {
        a.topology[2]=static_cast<std::uint32_t>(next);
        b.topology[1]=static_cast<std::uint32_t>(i);
      }
    }
    first=last; ++contour;
  };
  const auto point=[](SkPoint p) {return core::Point{p.x(),p.y()};};
  const auto quadratic=[&](core::Point c,core::Point end) {
        add({std::lerp(cursor.x,c.x,2.0/3),std::lerp(cursor.y,c.y,2.0/3)},
            {std::lerp(end.x,c.x,2.0/3),std::lerp(end.y,c.y,2.0/3)},end);
  };
  SkPath::Iter iterator(path,false);SkPoint points[4];
  for(auto verb=iterator.next(points);verb!=SkPath::kDone_Verb;verb=iterator.next(points)) {
    switch(verb) {
      case SkPath::kMove_Verb: close();cursor=start=point(points[0]);break;
      case SkPath::kLine_Verb: line(point(points[1]));break;
      case SkPath::kQuad_Verb: quadratic(point(points[1]),point(points[2]));break;
      case SkPath::kConic_Verb: {
        SkPoint quads[33];
        const int count=SkPath::ConvertConicToQuads(points[0],points[1],points[2],iterator.conicWeight(),quads,4);
        for(int i=0;i<count;++i) quadratic(point(quads[2*i+1]),point(quads[2*i+2]));
        break;
      }
      case SkPath::kCubic_Verb: add(point(points[1]),point(points[2]),point(points[3]));break;
      case SkPath::kClose_Verb: close();cursor=start;break;
      case SkPath::kDone_Verb: break;
    }
  }
  close();
}

void tree(Frame& frame) {
  std::uint32_t leaves=1;
  while (leaves<frame.curves.size()) leaves*=2;
  frame.parameters.extent[2]=static_cast<std::uint32_t>(frame.curves.size());
  frame.parameters.extent[3]=leaves;
  frame.nodes.resize(leaves*2);
  std::vector<std::uint32_t> order(frame.curves.size()); std::iota(order.begin(),order.end(),0U);
  const auto center=[&](std::uint32_t i, int axis) {
    const auto& c=frame.curves[i];
    return axis ? c.p0.y+c.p1.y+c.p2.y+c.p3.y : c.p0.x+c.p1.x+c.p2.x+c.p3.x;
  };
  const auto split=[&](auto&& self,std::size_t begin,std::size_t end,unsigned depth)->void {
    if(end-begin<=1) return;
    const auto middle=begin+(end-begin)/2;
    std::nth_element(order.begin()+begin,order.begin()+middle,order.begin()+end,
        [&](auto a,auto b){return center(a,depth%2)<center(b,depth%2);});
    self(self,begin,middle,depth+1);self(self,middle,end,depth+1);
  };
  split(split,0,order.size(),0);
  for(std::size_t i=0;i<order.size();++i) frame.nodes[leaves+i].curve=static_cast<std::int32_t>(order[i]);
}

struct GeometryCache final {
  struct Entry {
    std::uint32_t path;
    std::array<double, 4> linear;
    std::vector<Curve> curves;
    std::vector<spectral::Node> nodes;
    std::size_t bytes() const { return curves.capacity()*sizeof(Curve)+nodes.capacity()*sizeof(spectral::Node); }
  };
  std::deque<Entry> entries;
  static constexpr std::size_t budget=16*1024*1024;
  template<class Map>
  void prepare(Frame& frame,const std::shared_ptr<const SkPath>& path,
               const core::AffineTransform& transform,Map&& map) {
    const std::array linear{transform.a,transform.b,transform.c,transform.d};
    const auto fingerprint=path->getGenerationID();
    const auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& entry){
      return entry.linear==linear && entry.path==fingerprint;
    });
    if(found!=entries.end()) {
      auto entry=std::move(*found);entries.erase(found);
      frame.curves=entry.curves;frame.nodes=entry.nodes;entries.push_front(std::move(entry));
    } else {
      append_curves(frame,*path,map);tree(frame);
      const std::size_t bytes=frame.curves.capacity()*sizeof(Curve)+frame.nodes.capacity()*sizeof(spectral::Node);
      if(bytes<=budget) {
        std::size_t used=bytes;
        for(const auto& entry:entries) used+=entry.bytes();
        while(!entries.empty() && (entries.size()>=16 || used>budget)) {
          used-=entries.back().bytes();entries.pop_back();
        }
        entries.push_front({fingerprint,linear,frame.curves,frame.nodes});
      }
    }
    frame.parameters.extent[2]=static_cast<std::uint32_t>(frame.curves.size());
    frame.parameters.extent[3]=static_cast<std::uint32_t>(frame.nodes.size()/2);
  }
};

void spectrum(Frame& frame, const core::SpectralRefractionSettings& settings) {
  if(settings.mode==core::SpectralInteraction::reflection && settings.dispersion==0) {
    frame.wavelengths.push_back({1,1,1,0});
    return;
  }
  const auto gaussian=[](double w,double center,double left,double right) {
    const double t=(w-center)*(w<center?left:right);return std::exp(-.5*t*t);
  };
  const auto count=frame.parameters.samples[2];
  std::array<double,3> sum{};
  for(std::uint32_t i=0;i<count;++i) {
    const double w=420+260*double(i)/double(count-1);
    const double x=1.056*gaussian(w,599.8,.0264,.0323)+.362*gaussian(w,442,.0624,.0374)-.065*gaussian(w,501.1,.049,.0382);
    const double y=.821*gaussian(w,568.8,.0213,.0247)+.286*gaussian(w,530.9,.0613,.0322);
    const double z=1.217*gaussian(w,437,.0845,.0278)+.681*gaussian(w,459,.0385,.0725);
    const double weight=(i==0 || i+1==count) ? .5 : 1.0;
    spectral::Float4 value{float(std::max(0.0,3.2406*x-1.5372*y-.4986*z)*weight),
        float(std::max(0.0,-.9689*x+1.8758*y+.0415*z)*weight),
        float(std::max(0.0,.0557*x-.204*y+1.057*z)*weight),
        settings.mode==core::SpectralInteraction::reflection ? float((w-550)/130) :
        float(std::max(1.0,settings.ior+settings.dispersion*(550.0*550.0/(w*w)-1.0)))};
    for(unsigned c=0;c<3;++c) sum[c]+=value[c];
    frame.wavelengths.push_back(value);
  }
  for(auto& value:frame.wavelengths) for(unsigned c=0;c<3;++c) value[c]/=static_cast<float>(sum[c]);
}
} // namespace

bool draw_spectral_refraction(SkSurface& output,const sk_sp<SkImage>& input,
    const core::DrawItem& item,const core::EvaluatedEffect& effect,core::Rect bounds,
    double raster_scale,core::EvaluationQuality quality,std::shared_ptr<const SkPath> scope_boundary) {
  if(!input || raster_scale<=0) return false;
  const auto& settings=effect.spectral_refraction;
  const auto& m=item.world_matrix;
  const double determinant=m.a*m.d-m.b*m.c;
  if(std::abs(determinant)<1.0e-12) return true;
  const auto source=item.path ? item.path->bounds : item.local_bounds;
  const core::Point center{source.x+source.width*.5,source.y+source.height*.5};
  const double scale=std::max({1.0,std::hypot(m.a*source.width,m.b*source.width),std::hypot(m.c*source.height,m.d*source.height)});
  const auto map=[&](core::Point point)->Vec2 {
    const double x=point.x-center.x,y=point.y-center.y;
    return {float((m.a*x+m.c*y)/scale),float((m.b*x+m.d*y)/scale)};
  };
  Frame frame;
  auto& p=frame.parameters;
  p.extent={static_cast<std::uint32_t>(output.width()),static_cast<std::uint32_t>(output.height()),0,1};
  const auto boundary=scope_boundary ? std::move(scope_boundary) : spectral_boundary(item,effect);
  const bool analytic=bool(boundary);
  if(analytic) detail::render_caches().get<GeometryCache>().prepare(frame,boundary,m,map);
  else tree(frame);
  const auto waves=settings.mode==core::SpectralInteraction::reflection && settings.dispersion==0 ? 1U :
      quality==core::EvaluationQuality::interactive ? 25U : quality==core::EvaluationQuality::preview ? 49U : 97U;
  auto endpoints=quality==core::EvaluationQuality::interactive ? 65U : quality==core::EvaluationQuality::preview ? 129U : 257U;
  for(const auto& light:settings.lights) {
    if(!light.enabled || light.intensity<=0 || light.color.alpha<=0) continue;
    const double angle=light.direction*std::numbers::pi/180;
    const double dx=std::cos(angle),dy=std::sin(angle);
    const auto origin=map({light.x,light.y});
    const double vx=m.a*dx+m.c*dy,vy=m.b*dx+m.d*dy,length=std::hypot(vx,vy);
    if(length<1.0e-12) continue;
    const auto color=working_color(light.color);
    const double fan_width=raster_scale*(light.width+2*settings.distance*std::abs(std::sin(light.spread*std::numbers::pi/360)));
    const double spacing=quality==core::EvaluationQuality::interactive?4:quality==core::EvaluationQuality::preview?2:1;
    while(endpoints<2049 && double(endpoints-1)<fan_width/spacing) endpoints=2*(endpoints-1)+1;
    frame.lights.push_back({{origin.x,origin.y,float((-m.a*dy+m.c*dx)*light.width*.5/scale),float((-m.b*dy+m.d*dx)*light.width*.5/scale)},
        {float(vx/length),float(vy/length),float(light.spread*std::numbers::pi/180),light.show_incoming?1.0F:0.0F},
         {color.fR,color.fG,color.fB,float(light.intensity*color.fA)},
         {float(light.travel),float(light.length),float(light.fade),light.pulse_enabled?1.0F:0.0F}});
  }
  if(frame.lights.empty()) return true;
  const auto lights=static_cast<std::uint32_t>(frame.lights.size());
  p.samples={lights,std::min(endpoints,std::max(3U,65536U/(lights*waves))),waves,16};
  p.optics={float(settings.ior),float(settings.dispersion),float(settings.distance),1.0e-7F};
  p.coverage={float(settings.alpha_threshold),analytic?0.0F:1.0F,boundary && boundary->getFillType()==SkPathFillType::kEvenOdd?1.0F:0.0F,
      settings.mode==core::SpectralInteraction::reflection?1.0F:0.0F};
  p.to_pixel_x={float(m.d*scale*raster_scale/determinant),float(-m.c*scale*raster_scale/determinant),float((center.x-bounds.x)*raster_scale),float(1/raster_scale)};
  p.to_pixel_y={float(-m.b*scale*raster_scale/determinant),float(m.a*scale*raster_scale/determinant),float((center.y-bounds.y)*raster_scale),0};
  p.tiles={(p.extent[0]+15)/16,(p.extent[1]+15)/16,0,0};
  spectrum(frame,settings);
  auto* context=GrAsDirectContext(output.recordingContext());
  if(!context) return false;
  auto raw=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,
      working_info(output.width(),output.height()),0,kTopLeft_GrSurfaceOrigin,nullptr);
  if(!raw || !spectral::compute(*raw,input,frame)) return false;
  static const auto finish=SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader radiance;
    half4 main(float2 p) {
      half3 rgb=radiance.eval(p).rgb;
      return half4(rgb,clamp(max(max(rgb.r,rgb.g),rgb.b),0,1));
    }
  )")).effect;
  if(!finish) return false;
  const auto image=raw->makeImageSnapshot();
  if(!image) return false;
  SkRuntimeShaderBuilder builder(finish);
  builder.child("radiance")=image->makeShader(SkSamplingOptions{});
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(builder.makeShader());
  if(!paint.getShader()) return false;
  output.getCanvas()->drawPaint(paint);
  return true;
}
} // namespace vecto::renderer
