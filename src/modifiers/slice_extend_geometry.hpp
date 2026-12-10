#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "../geometry/point_math.hpp"
#include <cmath>
#include <limits>

namespace vecto::core::slice_detail {
using Curve = std::array<Point, 4>;
using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::dot;
using geometry::point_math::cross;
using geometry::point_math::length;
using geometry::point_math::update_bounds;
inline Point mix(Point a, Point b, double t) { return geometry::point_math::lerp(a, b, t); }
inline Point unit(Point p) { const auto l=length(p); return l>1e-12 ? mul(p,1/l) : Point{}; }
inline Point at(const Curve& p, double t) {
  return mix(mix(mix(p[0],p[1],t),mix(p[1],p[2],t),t),
             mix(mix(p[1],p[2],t),mix(p[2],p[3],t),t),t);
}
inline Point tangent(const Curve& p, double t) {
  return mul(mix(mix(sub(p[1],p[0]),sub(p[2],p[1]),t),
                 mix(sub(p[2],p[1]),sub(p[3],p[2]),t),t),3);
}
inline Curve cubic(Point start, Point first, const PathElement& e) {
  if (e.verb==PathVerb::cubic) return {start,e.points[0],e.points[1],e.points[2]};
  if (e.verb==PathVerb::quadratic)
    return {start,mix(start,e.points[0],2.0/3),mix(e.points[1],e.points[0],2.0/3),e.points[1]};
  const auto end=e.verb==PathVerb::close ? first : e.points[0];
  return {start,mix(start,end,1.0/3),mix(start,end,2.0/3),end};
}
struct Polyline { std::vector<Point> points; bool closed{}; };
inline bool flatten_curve(const Curve& curve, std::vector<Point>& out, double tolerance) {
  constexpr std::size_t kLimit=32768;
  // A full output reports flat so append can fail before any further flatness work.
  auto flat=[&](const Curve& p) {
    if (out.size()>=kLimit) return true;
    const auto d1=sub(p[1],mix(p[0],p[3],1.0/3)), d2=sub(p[2],mix(p[0],p[3],2.0/3));
    return std::max(length(d1),length(d2))<=tolerance;
  };
  auto append=[&](const Curve& p) {
    if (out.size()>=kLimit) return false;
    out.push_back(p[3]); return true;
  };
  return geometry::point_math::subdivide_cubic(curve,0,20,false,flat,append,
      [](Point a, Point b) { return mix(a,b,.5); });
}
inline std::vector<Polyline> flatten_path(const CanonicalPath& path, double tolerance=.02) {
  std::vector<Polyline> result;
  Point current{}, first{};
  std::size_t count{};
  for (const auto& e:path.elements) {
    if (e.verb==PathVerb::move) {
      result.push_back({{e.points[0]}}); current=first=e.points[0]; continue;
    }
    if (result.empty()) return {};
    auto& line=result.back();
    const auto p=cubic(current,first,e);
    const auto previous=line.points.size();
    if (!flatten_curve(p,line.points,tolerance)) return {};
    count+=line.points.size()-previous;
    if (count>65536) return {};
    current=p[3]; line.closed|=e.verb==PathVerb::close;
  }
  return result;
}
inline double point_segment_distance(Point p, Point a, Point b) {
  const auto d=sub(b,a); const double square=dot(d,d);
  return length(sub(p,mix(a,b,square>1e-24 ? std::clamp(dot(sub(p,a),d)/square,0.0,1.0) : 0)));
}
inline bool intersects(Point a, Point b, Point c, Point d, double epsilon=1e-9) {
  const auto u=sub(b,a), v=sub(d,c); const double det=cross(u,v);
  if (std::abs(det)<1e-14) return false;
  const double t=cross(sub(c,a),v)/det, s=cross(sub(c,a),u)/det;
  return t>epsilon && t<1-epsilon && s>epsilon && s<1-epsilon;
}
} // namespace vecto::core::slice_detail
