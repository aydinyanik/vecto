#include "filled_region_triangulation.hpp"
#include "point_math.hpp"
#ifdef VECTO_HAS_EARCUT
#include <earcut.h>
#endif
#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::geometry {
#ifdef VECTO_HAS_EARCUT
namespace {
using core::Point;
using point_math::orientation;
double area(const RegionRing& p) {
  double a{};for(std::size_t i=1;i+1<p.size();++i)a+=orientation(p[0],p[i],p[i+1]);return a*.5;
}
bool contains(const RegionRing& ring,Point p) {
  bool inside=false;
  for(std::size_t i=0,j=ring.size()-1;i<ring.size();j=i++) {
    const auto a=ring[i],b=ring[j];
    if((a.y>p.y)!=(b.y>p.y) && p.x<(b.x-a.x)*(p.y-a.y)/(b.y-a.y)+a.x) inside=!inside;
  }
  return inside;
}
// A ring that passes through the same vertex more than once (rose petals meeting
// at their centre) splits there into simple loops. Earcut drops area around such
// a self-touching vertex; the loops classify and triangulate like separate lobes.
void append_simple_loops(const RegionRing& ring,std::vector<RegionRing>& loops) {
  RegionRing path;
  for(const auto point:ring) {
    const auto repeat=std::ranges::find_if(path,[&](Point q){return q.x==point.x&&q.y==point.y;});
    if(repeat!=path.end()) {
      RegionRing loop(repeat,path.end());
      path.erase(std::next(repeat),path.end());
      if(loop.size()>=3)loops.push_back(std::move(loop));
      continue;
    }
    path.push_back(point);
  }
  if(path.size()>=3)loops.push_back(std::move(path));
}
}
#endif
bool triangulate_filled_rings(const std::vector<RegionRing>& input_rings,
    core::FillRule rule,std::vector<RegionRing>& pieces,std::stop_token stop) {
#ifndef VECTO_HAS_EARCUT
  (void)input_rings;(void)rule;(void)pieces;(void)stop;return false;
#else
  std::vector<RegionRing> rings;
  for(const auto& ring:input_rings)append_simple_loops(ring,rings);
  // Reject crossings and overlapping edges before earcut. Distinct filled lobes
  // may meet at an endpoint after canonical fill normalization.
  struct Segment {Point a,b;std::size_t ring,index;};std::vector<Segment> segments;
  for(std::size_t r=0;r<rings.size();++r) for(std::size_t i=0;i<rings[r].size();++i)
    segments.push_back({rings[r][i],rings[r][(i+1)%rings[r].size()],r,i});
  for(std::size_t i=0;i<segments.size();++i) {
    if(stop.stop_requested())return false;
    for(std::size_t j=i+1;j<segments.size();++j) {
      const auto a=segments[i],b=segments[j];
      if(a.ring==b.ring && (a.index+1==b.index || (a.index==0 && b.index+1==rings[a.ring].size())))continue;
      if(std::max(a.a.x,a.b.x)<std::min(b.a.x,b.b.x) || std::max(b.a.x,b.b.x)<std::min(a.a.x,a.b.x) ||
         std::max(a.a.y,a.b.y)<std::min(b.a.y,b.b.y) || std::max(b.a.y,b.b.y)<std::min(a.a.y,a.b.y))continue;
      const auto ab0=orientation(a.a,a.b,b.a),ab1=orientation(a.a,a.b,b.b),ba0=orientation(b.a,b.b,a.a),ba1=orientation(b.a,b.b,a.b);
      if(ab0*ab1<0&&ba0*ba1<0)return false;
      if(ab0==0&&ab1==0) {
        const bool x=std::abs(a.a.x-a.b.x)>std::abs(a.a.y-a.b.y);
        const double a0=x?a.a.x:a.a.y,a1=x?a.b.x:a.b.y,b0=x?b.a.x:b.a.y,b1=x?b.b.x:b.b.y;
        if(std::min(std::max(a0,a1),std::max(b0,b1))>std::max(std::min(a0,a1),std::min(b0,b1)))return false;
      }
    }
  }
  std::vector<double> areas;for(const auto& ring:rings)areas.push_back(area(ring));
  std::vector<int> parents(rings.size(),-1),winding(rings.size());
  std::vector<bool> outer(rings.size()),hole(rings.size());
  double expected{};
  for(std::size_t i=0;i<rings.size();++i) {
    double enclosing=std::numeric_limits<double>::infinity();int depth=0,w=0;
    const Point probe{(rings[i][0].x+rings[i][1].x)*.5,(rings[i][0].y+rings[i][1].y)*.5};
    for(std::size_t j=0;j<rings.size();++j) if(i!=j && contains(rings[j],probe)) {
      ++depth;w+=areas[j]>0?1:-1;
      if(std::abs(areas[j])<enclosing) {enclosing=std::abs(areas[j]);parents[i]=int(j);}
    }
    const bool before=rule==core::FillRule::even_odd ? depth%2!=0 : w!=0;
    const bool after=rule==core::FillRule::even_odd ? !before : w+(areas[i]>0?1:-1)!=0;
    outer[i]=!before&&after;hole[i]=before&&!after;
    if(outer[i])expected+=std::abs(areas[i]);
    if(hole[i])expected-=std::abs(areas[i]);
  }
  std::vector<RegionRing> result;
  for(std::size_t i=0;i<rings.size();++i) if(outer[i]) {
    if(stop.stop_requested())return false;
    using Vertex=std::array<double,2>;
    std::vector<std::vector<Vertex>> polygon;std::vector<Point> vertices;
    const auto append=[&](std::size_t r) {
      std::vector<Vertex> contour;
      for(auto p:rings[r]) {contour.push_back({p.x,p.y});vertices.push_back(p);}
      polygon.push_back(std::move(contour));
    };
    append(i);
    for(std::size_t j=0;j<rings.size();++j) if(hole[j]) {
      int parent=parents[j];while(parent>=0&&!outer[parent])parent=parents[parent];
      if(parent==int(i))append(j);
    }
    const auto triangles=mapbox::earcut<std::uint32_t>(polygon);
    if(triangles.size()%3!=0)return false;
    for(std::size_t j=0;j<triangles.size();j+=3) {
      RegionRing triangle{vertices[triangles[j]],vertices[triangles[j+1]],vertices[triangles[j+2]]};
      if(area(triangle)<0)std::swap(triangle[1],triangle[2]);
      if(area(triangle)>1e-12)result.push_back(std::move(triangle));
    }
  }
  double actual{};for(const auto& p:result)actual+=area(p);
  if(std::abs(actual-expected)>std::max(1.,expected)*1e-9)return false;
  pieces=std::move(result);return true;
#endif
}
}
