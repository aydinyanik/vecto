#pragma once
#include "inflate_membrane.hpp"
#include "vecto/core/point_population.hpp"

namespace vecto::core::inflate_detail {
struct SkinContactWeight { std::size_t skin, point; Point gradient; };
struct SkinContact {
  double fraction{1}, clearance{};
  std::array<std::size_t,2> features{};
  std::vector<SkinContactWeight> weights;
};
struct SkinContacts { double fraction{1}; std::vector<SkinContact> constraints; };
// The entire path from the old skin to the proposed skin must remain valid.
// Testing only the endpoint lets a fold appear, pass through itself, and vanish;
// the next small parameter edit then jumps back to an earlier contact branch.
inline SkinContacts skin_contacts(const std::vector<std::vector<Point>>& from,
    const std::vector<std::vector<Point>>& to, const SkinOverlapMask& source_overlaps) {
  struct Vertex { Point at, velocity; std::size_t skin, span; double parameter; };
  struct Edge { Vertex a, b; double left, right, top, bottom; std::size_t skin, index, count; };
  std::vector<Edge> edges;
  std::vector<Vertex> outline;
  bool exhausted = false;
  SkinContact contact;
  SkinContacts result;
  double maximum_motion = 0;
  std::size_t current_skin{}, current_span{};
  const auto flat = [](const std::array<Point,4>& p) {
    const auto chord = sub(p[3],p[0]);
    const double length = std::hypot(chord.x,chord.y);
    const double first = dot(sub(p[1],p[0]),chord), second = dot(sub(p[2],p[0]),chord);
    return length > 1e-12 && first >= 0 && second >= first && second <= length*length &&
        std::max(std::abs(cross(sub(p[1],p[0]),chord)),
                 std::abs(cross(sub(p[2],p[0]),chord))) <= .0025*length;
  };
  const auto split = [](const std::array<Point,4>& p) {
    const auto a=mul(add(p[0],p[1]),.5), b=mul(add(p[1],p[2]),.5), c=mul(add(p[2],p[3]),.5);
    const auto d=mul(add(a,b),.5), e=mul(add(b,c),.5), middle=mul(add(d,e),.5);
    return std::array<std::array<Point,4>,2>{{{p[0],a,d,middle},{middle,e,c,p[3]}}};
  };
  const auto flatten = [&](auto&& self, const std::array<Point,4>& a,
                           const std::array<Point,4>& b, unsigned depth, double start, double end) -> void {
    if (outline.size() >= 32768) { exhausted=true; return; }
    if (depth == 10 || (flat(a) && flat(b))) {
      outline.push_back({a[0],sub(b[0],a[0]),current_skin,current_span,start}); return;
    }
    const auto left=split(a), right=split(b);
    const double middle = .5*(start+end);
    self(self,left[0],right[0],depth+1,start,middle);
    self(self,left[1],right[1],depth+1,middle,end);
  };
  for (std::size_t c=0; c<from.size(); ++c) {
    outline.clear();
    for (std::size_t i=0; i<from[c].size(); ++i) {
      const auto delta=sub(to[c][i],from[c][i]);
      if (!is_finite(delta.x) || !is_finite(delta.y)) return {0,{}};
      maximum_motion=std::max(maximum_motion,std::hypot(delta.x,delta.y));
      current_skin=c; current_span=i;
      flatten(flatten,cubic(from[c],i),cubic(to[c],i),0,0,1);
      if (exhausted) return {0,{}};
    }
    for (std::size_t i=0; i<outline.size(); ++i) {
      const auto a=outline[i], b=outline[(i+1)%outline.size()];
      const auto end_a=add(a.at,a.velocity), end_b=add(b.at,b.velocity);
      edges.push_back({a,b,std::min({a.at.x,b.at.x,end_a.x,end_b.x}),
          std::max({a.at.x,b.at.x,end_a.x,end_b.x}),std::min({a.at.y,b.at.y,end_a.y,end_b.y}),
          std::max({a.at.y,b.at.y,end_a.y,end_b.y}),c,i,outline.size()});
    }
  }
  if (maximum_motion < 1e-12) return result;
  double first_contact=1;
  bool contact_found=false;
  double cutoff=1;
  const auto add_weights = [&](const Vertex& vertex, Point normal, double scale) {
    const double t=vertex.parameter, u=1-t;
    const double basis[]{u*u*u/6,(3*t*t*t-6*t*t+4)/6,
                         (-3*t*t*t+3*t*t+3*t+1)/6,t*t*t/6};
    const auto n=from[vertex.skin].size();
    for (std::size_t i=0;i<4;++i) {
      const auto point=(vertex.span+n+i-1)%n;
      const auto gradient=mul(normal,scale*basis[i]);
      const auto existing=std::ranges::find_if(contact.weights,[&](const auto& w) {
        return w.skin==vertex.skin && w.point==point;
      });
      if (existing==contact.weights.end()) contact.weights.push_back({vertex.skin,point,gradient});
      else existing->gradient=add(existing->gradient,gradient);
    }
  };
  const auto on_segment = [&](const Edge& edge, const Vertex& point, double time) {
    if (time < 0 || time > cutoff) return;
    const auto a=add(edge.a.at,mul(edge.a.velocity,time));
    const auto b=add(edge.b.at,mul(edge.b.velocity,time));
    const auto p=add(point.at,mul(point.velocity,time));
    const auto direction=sub(b,a), relative=sub(p,a);
    const double length_squared=dot(direction,direction), projection=dot(relative,direction);
    if (length_squared < 1e-20) return;
    if (projection >= -1e-10 && projection <= length_squared+1e-10 &&
        std::abs(cross(direction,relative)) <= 1e-8*std::max(1.0,std::sqrt(length_squared))) {
      first_contact=std::min(first_contact,time);
      contact_found=true;
      const auto feature_a=point.skin*4096+point.span, feature_b=edge.skin*4096+edge.a.span;
      contact.features={std::min(feature_a,feature_b),std::max(feature_a,feature_b)};
      const auto existing=std::ranges::find_if(result.constraints,[&](const auto& c) {
        return c.features==contact.features;
      });
      if (existing!=result.constraints.end() && existing->fraction<=time) return;
      const double along=std::clamp(projection/length_squared,0.0,1.0);
      Point normal=mul(Point{-direction.y,direction.x},1/std::sqrt(length_squared));
      const auto velocity=sub(point.velocity,add(mul(edge.a.velocity,1-along),mul(edge.b.velocity,along)));
      if (dot(normal,velocity)>0) normal=mul(normal,-1);
      contact.weights.clear();
      add_weights(point,normal,1);
      add_weights(edge.a,normal,along-1); add_weights(edge.b,normal,-along);
      double gap=0;
      for (const auto& w : contact.weights) gap+=dot(w.gradient,from[w.skin][w.point]);
      contact.clearance=std::min(.02,std::max(0.0,gap*.5));
      contact.fraction=time;
      if (existing!=result.constraints.end()) *existing=contact;
      else if (result.constraints.size()<24) result.constraints.push_back(contact);
      else *std::ranges::max_element(result.constraints,{},&SkinContact::fraction)=contact;
      if (result.constraints.size()==24)
        cutoff=std::ranges::max_element(result.constraints,{},&SkinContact::fraction)->fraction;
    }
  };
  const auto point_contact = [&](const Edge& edge, const Vertex& point) {
    const auto direction=sub(edge.b.at,edge.a.at), motion=sub(edge.b.velocity,edge.a.velocity);
    const auto relative=sub(point.at,edge.a.at), velocity=sub(point.velocity,edge.a.velocity);
    const double a=cross(motion,velocity), b=cross(direction,velocity)+cross(motion,relative);
    const double c=cross(direction,relative), epsilon=1e-12*std::max({1.0,std::abs(a),std::abs(b),std::abs(c)});
    if (std::abs(a) <= epsilon) {
      if (std::abs(b) > epsilon) on_segment(edge,point,-c/b);
      else if (std::abs(c) <= epsilon) {
        // Collinear motion first meets at an endpoint.
        for (const auto endpoint : {edge.a,edge.b}) {
          const auto d=sub(point.at,endpoint.at), v=sub(point.velocity,endpoint.velocity);
          if (std::abs(v.x) > std::abs(v.y) && std::abs(v.x) > 1e-12) on_segment(edge,point,-d.x/v.x);
          else if (std::abs(v.y) > 1e-12) on_segment(edge,point,-d.y/v.y);
        }
      }
      return;
    }
    const double discriminant=b*b-4*a*c;
    if (discriminant < 0) return;
    const double q=-.5*(b+std::copysign(std::sqrt(discriminant),b));
    if (std::abs(q) > epsilon) { on_segment(edge,point,q/a); on_segment(edge,point,c/q); }
    else on_segment(edge,point,-b/(2*a));
  };
  std::ranges::sort(edges,{},&Edge::left);
  for (std::size_t i=0; i<edges.size(); ++i) {
    const auto& a=edges[i];
    for (std::size_t j=i+1; j<edges.size() && edges[j].left <= a.right; ++j) {
      const auto& b=edges[j];
      if ((!source_overlaps.empty() && source_overlaps[a.skin][b.skin]) ||
          b.top > a.bottom || b.bottom < a.top || (a.skin == b.skin &&
          ((a.index+1)%a.count == b.index || (b.index+1)%a.count == a.index))) continue;
      if (dot(a.a.velocity,a.a.velocity)+dot(a.b.velocity,a.b.velocity)+
          dot(b.a.velocity,b.a.velocity)+dot(b.b.velocity,b.b.velocity) < 1e-24) continue;
      point_contact(a,b.a); point_contact(a,b.b); point_contact(b,a.a); point_contact(b,a.b);
    }
  }
  result.fraction=contact_found ? std::max(0.0,first_contact-.02/maximum_motion) : 1;
  return result;
}
} // namespace vecto::core::inflate_detail
