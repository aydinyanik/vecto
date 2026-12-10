#include "vecto/geometry/soft_body_mesh.hpp"
#include "vecto/core/evaluator.hpp"
#include "point_math.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::geometry {
namespace {
using core::Point;
using point_math::cross;
using point_math::sub;
SoftBodyMesh::Binding bind_point(const SoftBodyMesh& mesh,Point p,double tolerance) {
  SoftBodyMesh::Binding closest;double distance=tolerance*tolerance;
  for(const auto& tri:mesh.triangles) {
    const auto a=mesh.vertices[tri[0]],b=mesh.vertices[tri[1]],c=mesh.vertices[tri[2]];
    const double area=cross(sub(b,a),sub(c,a));
    const double v=cross(sub(p,a),sub(c,a))/area,w=cross(sub(b,a),sub(p,a))/area;
    const std::array<double,3> weights{1-v-w,v,w};
    if(*std::ranges::min_element(weights)>=-1e-8)return {tri,weights};
    for(std::size_t i=0;i<3;++i) {
      const auto x=mesh.vertices[tri[i]],d=sub(mesh.vertices[tri[(i+1)%3]],x),q=sub(p,x);
      const double t=std::clamp((q.x*d.x+q.y*d.y)/(d.x*d.x+d.y*d.y),0.,1.);
      const auto error=sub(q,{d.x*t,d.y*t});const double square=error.x*error.x+error.y*error.y;
      if(square<=distance) {
        distance=square;closest.nodes=tri;closest.weights={};closest.weights[i]=1-t;closest.weights[(i+1)%3]=t;
      }
    }
  }
  if(closest.weights[0]+closest.weights[1]+closest.weights[2]==0)
    throw std::runtime_error("Soft Body stroke binding lies outside its rest mesh");
  return closest;
}
}
void bind_soft_body_path(SoftBodyMesh& mesh,const core::CanonicalPath& source,double tolerance,std::stop_token stop) {
  const auto path=flatten_soft_body_path(source,tolerance,stop);
  Point cursor{},first{};std::size_t count{};
  const auto append=[&](Point p) {
    if(++count>8192)throw std::runtime_error("Soft Body stroke reconstruction limit exceeded");
    mesh.skin.back().points.push_back(bind_point(mesh,p,tolerance));
  };
  const auto segment=[&](Point a,Point b) {
    // Split at rest-triangle crossings: each resulting segment uses one affine
    // map, so a deformed stroke never shortcuts across several mesh cells.
    std::vector<double> cuts{1};const auto d=sub(b,a);
    for(const auto edge:mesh.edges) {
      const auto x=mesh.vertices[edge[0]],e=sub(mesh.vertices[edge[1]],x),q=sub(x,a);
      const double denominator=cross(d,e);if(std::abs(denominator)<1e-12)continue;
      const double t=cross(q,e)/denominator,u=cross(q,d)/denominator;
      if(t>1e-8&&t<1-1e-8&&u>=-1e-8&&u<=1+1e-8)cuts.push_back(t);
    }
    std::ranges::sort(cuts);double previous=-1;
    for(const auto t:cuts)if(t-previous>1e-8){append({a.x+t*d.x,a.y+t*d.y});previous=t;}
  };
  for(const auto& e:path.elements) {
    if(stop.stop_requested())throw std::runtime_error("Soft Body construction cancelled");
    if(e.verb==core::PathVerb::move){mesh.skin.emplace_back();first=cursor=e.points[0];append(cursor);}
    else if(e.verb==core::PathVerb::line){segment(cursor,e.points[0]);cursor=e.points[0];}
    else if(e.verb==core::PathVerb::close){segment(cursor,first);mesh.skin.back().closed=true;cursor=first;}
  }
}
}
