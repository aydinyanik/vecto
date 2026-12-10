#pragma once
#include "solid/geometry/solid_surface.hpp"
#include "solid/geometry/solid_smoothing.hpp"

namespace vecto::solid {
// Recover a continuous derivative of the authored surface's scalar field on the
// cached domain. Weight the original curved faces, not the arbitrary thin strips
// introduced solely for ray-intersection accuracy.
inline std::vector<core::Point> surface_profile_gradients(const SurfaceBasis& basis,
    const core::SolidIntent& intent) {
  const bool inflate=intent.mode==core::SolidMode::inflate;
  const auto radius=std::min(intent.bevel_radius,intent.depth/2);
  Mesh surface;
  std::vector<double> field,weight(basis.points.size());
  std::vector<core::Point> gradient(basis.points.size());
  for (std::size_t i=0;i<basis.points.size();++i) {
    const auto p=basis.points[i];
    const auto d=std::min(radius,basis.distance[i]);
    const auto height=inflate ? intent.inflate_amount*basis.puff[i] :
        intent.depth/2-radius+std::sqrt(std::max(0.,d*(2*radius-d)));
    surface.vertices.push_back({float(p.x),float(p.y),float(height)});
    field.push_back(inflate ? basis.puff[i]*basis.puff[i] : basis.distance[i]);
  }
  for (const auto t:basis.triangles) {
    const auto a=basis.points[t.a],b=basis.points[t.b],c=basis.points[t.c];
    const auto ab=field[t.b]-field[t.a],ac=field[t.c]-field[t.a];
    const auto area=(b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);
    const core::Point g{(ab*(c.y-a.y)-ac*(b.y-a.y))/area,
                        ((b.x-a.x)*ac-(c.x-a.x)*ab)/area};
    const auto face=smoothing_detail::face(surface,t,intent.smoothing);
    const auto ids=smoothing_detail::indices(t);
    for (unsigned corner=0;corner<3;++corner) {
      const auto i=ids[corner];
      const auto w=smoothing_detail::length(face.weighted[corner]);
      gradient[i].x+=g.x*w;gradient[i].y+=g.y*w;weight[i]+=w;
    }
  }
  std::vector<core::Point> outward(basis.points.size());
  for (const auto edge:basis.rim) {
    const auto a=basis.points[edge[0]],b=basis.points[edge[1]];
    const auto length=std::hypot(b.x-a.x,b.y-a.y);
    for (const auto i:edge) {outward[i].x+=(b.y-a.y)/length;outward[i].y-=(b.x-a.x)/length;}
  }
  for (std::size_t i=0;i<gradient.size();++i) {
    gradient[i].x/=weight[i];gradient[i].y/=weight[i];
    // u/d is constant along the outline: its derivative is perpendicular to it.
    // Retain its recovered magnitude and the exact symmetric rim tangent.
    const auto length=std::hypot(outward[i].x,outward[i].y);
    if (basis.boundary[i] && length>0) {
      const auto scale=-std::hypot(gradient[i].x,gradient[i].y)/length;
      gradient[i]={outward[i].x*scale,outward[i].y*scale};
    }
  }
  return gradient;
}
} // namespace vecto::solid
