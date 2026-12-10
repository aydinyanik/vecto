#pragma once

#include "vecto/core/canonical_path.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::geometry {

inline std::array<core::Point, 4> selection_edge_coefficients(
    core::Point start, const core::PathElement& e) {
  using core::Point;
  const auto add = [](Point a, Point b) { return Point{a.x+b.x,a.y+b.y}; };
  const auto mul = [](Point a, double s) { return Point{a.x*s,a.y*s}; };
  std::array<Point,4> c{start};
  if (e.verb == core::PathVerb::cubic) {
    c[1] = mul(add(e.points[0],mul(start,-1)),3);
    c[2] = mul(add(add(e.points[1],mul(e.points[0],-2)),start),3);
    c[3] = add(add(e.points[2],mul(e.points[1],-3)),add(mul(e.points[0],3),mul(start,-1)));
  } else if (e.verb == core::PathVerb::quadratic) {
    c[1] = mul(add(e.points[0],mul(start,-1)),2);
    c[2] = add(add(e.points[1],mul(e.points[0],-2)),start);
  } else c[1] = add(e.points[0],mul(start,-1));
  return c;
}

// Split at ordinate extrema before intersecting a ray. This avoids winding
// assumptions and polygonal tolerances that misclassify very thin curved bands.
inline unsigned selection_edge_crossings(core::Point start,
    const core::PathElement& edge, core::Point point) {
  const auto c = selection_edge_coefficients(start, edge);
  const auto at = [&](double t) {
    return core::Point{((c[3].x*t+c[2].x)*t+c[1].x)*t+c[0].x,
                       ((c[3].y*t+c[2].y)*t+c[1].y)*t+c[0].y};
  };
  // Unused cuts stay at the endpoint so the fixed-size sort preserves the prefix.
  std::array<double,4> cuts{0,1,1,1};
  std::size_t count=2;
  const auto root = [&](double t) { if(t>0 && t<1) cuts[count++]=t; };
  const double a=3*c[3].y,b=2*c[2].y,d=c[1].y;
  if(a==0) { if(b!=0) root(-d/b); }
  else if(const double discriminant=b*b-4*a*d; discriminant>=0) {
    const double q=-0.5*(b+std::copysign(std::sqrt(discriminant),b));
    if(q!=0) {root(q/a);root(d/q);} else root(-b/(2*a));
  }
  std::sort(cuts.begin(),cuts.end());
  unsigned crossings{};
  for(std::size_t i=1;i<count;++i) {
    double low=cuts[i-1],high=cuts[i];
    const auto first=at(low),last=at(high);
    if((first.y>point.y)==(last.y>point.y))continue;
    const bool ascending=last.y>first.y;
    for(unsigned step=0;step<54;++step) {
      const double middle=(low+high)*0.5;
      if((at(middle).y<point.y)==ascending)low=middle;else high=middle;
    }
    crossings+=at((low+high)*0.5).x>point.x;
  }
  return crossings;
}

inline bool selection_contour_contains(const core::CanonicalPath& path,
    std::size_t first, std::size_t end, core::Point point) {
  auto current=path.elements[first].points[0];
  const auto start=current;
  unsigned crossings{};
  for(std::size_t i=first+1;i<end;++i) {
    auto edge=path.elements[i];
    if(edge.verb==core::PathVerb::close) {edge.verb=core::PathVerb::line;edge.points[0]=start;}
    crossings+=selection_edge_crossings(current,edge,point);
    current=edge.points[edge.verb==core::PathVerb::cubic?2:edge.verb==core::PathVerb::quadratic?1:0];
  }
  return crossings%2!=0;
}

}  // namespace vecto::geometry
