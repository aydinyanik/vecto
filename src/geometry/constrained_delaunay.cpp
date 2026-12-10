#include "constrained_delaunay.hpp"
#include "point_math.hpp"
#include <algorithm>
#include <cmath>
#include <map>

namespace vecto::geometry {
namespace {
using core::Point;
using Triangle=std::array<std::size_t,3>;
using Edge=std::pair<std::size_t,std::size_t>;
using point_math::orientation;
Triangle ordered(std::size_t a,std::size_t b,std::size_t c,const std::vector<Point>& points) {
  return orientation(points[a],points[b],points[c])>0 ? Triangle{a,b,c}:Triangle{b,a,c};
}
using point_math::incircle;
bool has_edge(Triangle t,Edge e) {
  return std::ranges::find(t,e.first)!=t.end() && std::ranges::find(t,e.second)!=t.end();
}
std::size_t opposite(Triangle t,Edge e) {for(auto v:t)if(v!=e.first&&v!=e.second)return v;return t[0];}
}
bool constrained_delaunay(const std::vector<RegionRing>& contours,core::FillRule rule,
    const std::vector<Point>& interior,std::vector<RegionRing>& output,std::stop_token stop) {
  constexpr std::size_t kMaxPoints = 4096;
  std::size_t boundary_points = 0;
  // Bound edge-pair validation before triangulation, even if it would discard vertices.
  for (const auto& contour : contours) {
    if (contour.size() > kMaxPoints - boundary_points) {
      return false;
    }
    boundary_points += contour.size();
  }
  std::vector<RegionRing> base;
  if(!triangulate_filled_rings(contours,rule,base,stop))return false;
  std::vector<Point> points;std::map<std::pair<double,double>,std::size_t> ids;
  const auto index=[&](Point p) {
    const auto key=std::pair{p.x,p.y};const auto [it,inserted]=ids.emplace(key,points.size());
    if(inserted)points.push_back(p);
    return it->second;
  };
  std::vector<Triangle> triangles;
  for(const auto& t:base)triangles.push_back({index(t[0]),index(t[1]),index(t[2])});
  if (points.size() > kMaxPoints || triangles.size() > 8192) {
    return false;
  }
  // Insert samples into their existing filled triangle. Points on shared edges
  // split both incident triangles, preventing T junctions and area loss.
  for(auto p:interior) {
    if(stop.stop_requested())return false;
    if (points.size() >= kMaxPoints) {
      return false;
    }
    if(std::ranges::any_of(points,[&](Point q){return std::hypot(q.x-p.x,q.y-p.y)<1e-7;}))continue;
    const auto vertex=points.size();std::vector<std::size_t> containing;
    for(std::size_t i=0;i<triangles.size();++i) {
      const auto t=triangles[i];
      if(orientation(points[t[0]],points[t[1]],p)>=-1e-10 &&
         orientation(points[t[1]],points[t[2]],p)>=-1e-10 && orientation(points[t[2]],points[t[0]],p)>=-1e-10)
        containing.push_back(i);
    }
    if(containing.empty())continue;
    points.push_back(p);
    std::vector<Triangle> replacements;
    for(auto i:containing) {
      const auto t=triangles[i];
      for(int e=0;e<3;++e)if(orientation(points[t[e]],points[t[(e+1)%3]],p)>1e-10)
        replacements.push_back({t[e],t[(e+1)%3],vertex});
    }
    for(auto it=containing.rbegin();it!=containing.rend();++it)triangles.erase(triangles.begin()+*it);
    triangles.insert(triangles.end(),replacements.begin(),replacements.end());
    if(triangles.size()>8192)return false;
  }
  // Boundary edges have only one incident triangle and are never considered.
  // Stable edge order plus strict incircle ties make replay deterministic.
  for(int pass=0;pass<256;++pass) {
    if(stop.stop_requested())return false;
    std::map<Edge,std::vector<std::size_t>> adjacency;
    for(std::size_t i=0;i<triangles.size();++i)for(int e=0;e<3;++e)
      adjacency[std::minmax(triangles[i][e],triangles[i][(e+1)%3])].push_back(i);
    bool changed=false;
    for(const auto& [edge,incident]:adjacency) {
      if(incident.size()!=2)continue;
      auto& a=triangles[incident[0]];auto& b=triangles[incident[1]];
      if(!has_edge(a,edge)||!has_edge(b,edge))continue;
      const auto x=opposite(a,edge),y=opposite(b,edge);
      if(orientation(points[x],points[y],points[edge.first])*orientation(points[x],points[y],points[edge.second])>=-1e-12)continue;
      const double scale=std::max({1.,std::hypot(points[a[0]].x-points[y].x,points[a[0]].y-points[y].y),
          std::hypot(points[a[1]].x-points[y].x,points[a[1]].y-points[y].y),
          std::hypot(points[a[2]].x-points[y].x,points[a[2]].y-points[y].y)});
      if(incircle(points[a[0]],points[a[1]],points[a[2]],points[y])<=1e-12*std::pow(scale,4))continue;
      a=ordered(x,y,edge.first,points);b=ordered(y,x,edge.second,points);changed=true;
    }
    if(!changed)break;
    if(pass==255)return false;
  }
  output.clear();output.reserve(triangles.size());
  for(auto t:triangles)output.push_back({points[t[0]],points[t[1]],points[t[2]]});
  return true;
}
}
