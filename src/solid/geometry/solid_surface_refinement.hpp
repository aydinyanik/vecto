#pragma once
#include "solid/geometry/solid_surface.hpp"
#include "solid/geometry/solid_surface_derivatives.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <tuple>

namespace vecto::solid {
// Slice the cached scalar field along shared curved-profile levels. In each
// strip two triangle corners have equal height, avoiding the false sideways
// slopes of skew triangles across a square-root rim. No Poisson solve is repeated.
inline SurfaceBasis refine_surface_profile(const SurfaceBasis& source,const core::SolidIntent& intent) {
  auto basis=source;
  const bool inflate=intent.mode==core::SolidMode::inflate;
  const double radius=std::min(intent.bevel_radius,intent.depth/2);
  if (!inflate && radius==0) return basis;
  basis.profile_gradient=surface_profile_gradients(source,intent);
  auto min=basis.points.front(),max=min;
  for (const auto p:basis.points) {
    min.x=std::min(min.x,p.x);min.y=std::min(min.y,p.y);
    max.x=std::max(max.x,p.x);max.y=std::max(max.y,p.y);
  }
  const auto extent=std::max(max.x-min.x,max.y-min.y),height=inflate ? intent.inflate_amount : radius;
  constexpr double half_pi=1.57079632679489661923;
  const auto count=unsigned(std::clamp(std::ceil(half_pi*std::sqrt(std::max(extent*.5,height)/(extent*.002))),16.,128.));
  std::vector<double> levels;
  for (unsigned i=0;i<=count;++i) {
    const auto angle=half_pi*i/count;
    levels.push_back(inflate ? std::sin(angle)*std::sin(angle) : radius*(1-std::cos(angle)));
  }
  levels.front()=0;levels.back()=inflate ? 1 : radius;
  std::vector<double> fields;
  std::vector<std::pair<std::uint32_t,std::uint32_t>> source_edges;
  for (std::uint32_t i=0;i<basis.points.size();++i) {
    auto value=inflate ? basis.puff[i]*basis.puff[i] : basis.distance[i];
    if (value>0 && value<levels.back()) {
      const auto profile=[&](double v) {return inflate ? height*std::sqrt(v) : std::sqrt(v*(2*radius-v));};
      const auto upper=std::lower_bound(levels.begin()+1,levels.end(),value);
      auto closest=*upper;
      if (upper>levels.begin()+1 && profile(value)-profile(*(upper-1))<profile(closest)-profile(value)) closest=*(upper-1);
      // Snap nearly coincident profile heights consistently before clipping,
      // rather than creating sub-pixel slivers around an original domain vertex.
      if (std::abs(profile(value)-profile(closest))<extent*.0002) {
        value=closest;
        if (inflate) basis.puff[i]=std::sqrt(value);else basis.distance[i]=value;
      }
    }
    fields.push_back(value);
    source_edges.emplace_back(i,i);
  }
  const auto field=[&](std::uint32_t i) {return fields[i];};
  std::map<std::tuple<std::uint32_t,std::uint32_t,unsigned>,std::uint32_t> intersections;
  const auto intersect=[&](std::uint32_t a,std::uint32_t b,unsigned level) {
    // Both sides of every strip must reuse the same original-edge crossing,
    // even when clipping has already shortened that edge at the previous level.
    const auto edge=source_edges[a].first!=source_edges[a].second ? source_edges[a] :
                    source_edges[b].first!=source_edges[b].second ? source_edges[b] : std::pair{a,b};
    a=edge.first;b=edge.second;
    if (a>b) std::swap(a,b);
    const auto key=std::tuple{a,b,level};
    if (const auto found=intersections.find(key);found!=intersections.end()) return found->second;
    const auto t=std::clamp((levels[level]-field(a))/(field(b)-field(a)),0.,1.);
    if (t<=1e-6) return a;
    if (t>=1-1e-6) return b;
    if (basis.points.size()>=32768) throw std::runtime_error("Solid curvature exceeds the derived vertex budget");
    const auto index=std::uint32_t(basis.points.size());intersections.emplace(key,index);
    const auto p=basis.points[a],q=basis.points[b];
    basis.points.push_back({p.x+(q.x-p.x)*t,p.y+(q.y-p.y)*t});
    basis.distance.push_back(inflate ? basis.distance[a]*(1-t)+basis.distance[b]*t : levels[level]);
    basis.puff.push_back(inflate ? std::sqrt(levels[level]) : std::sqrt(basis.puff[a]*basis.puff[a]*(1-t)+basis.puff[b]*basis.puff[b]*t));
    basis.boundary.push_back(false);
    const auto g=basis.profile_gradient[a],h=basis.profile_gradient[b];
    basis.profile_gradient.push_back({g.x+(h.x-g.x)*t,g.y+(h.y-g.y)*t});
    fields.push_back(levels[level]);source_edges.emplace_back(a,b);
    return index;
  };
  const auto clip=[&](std::vector<std::uint32_t> polygon,unsigned level,bool above) {
    std::vector<std::uint32_t> result;
    const auto append=[&](std::uint32_t i) {if (result.empty() || result.back()!=i) result.push_back(i);};
    for (std::size_t i=0;i<polygon.size();++i) {
      const auto a=polygon[i],b=polygon[(i+1)%polygon.size()];
      const bool in_a=above ? field(a)>=levels[level] : field(a)<=levels[level];
      const bool in_b=above ? field(b)>=levels[level] : field(b)<=levels[level];
      if (in_a) append(a);
      if (in_a!=in_b) append(intersect(a,b,level));
    }
    if (result.size()>1 && result.front()==result.back()) result.pop_back();
    return result;
  };
  basis.triangles.clear();
  for (const auto t:source.triangles) {
    const auto low=std::min({field(t.a),field(t.b),field(t.c)}),high=std::max({field(t.a),field(t.b),field(t.c)});
    for (unsigned band=0;band<count;++band) {
      if (high<levels[band] || (low>=levels[band+1] && band+1<count)) continue;
      auto polygon=clip({t.a,t.b,t.c},band,true);
      if (band+1<count) polygon=clip(std::move(polygon),band+1,false);
      for (std::size_t i=1;i+1<polygon.size();++i) basis.triangles.push_back({polygon[0],polygon[i],polygon[i+1]});
    }
  }
  return basis;
}
} // namespace vecto::solid
