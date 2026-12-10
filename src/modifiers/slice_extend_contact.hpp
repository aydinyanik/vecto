#pragma once
#include "slice_extend_path.hpp"

namespace vecto::core::slice_detail {
struct MovingPoint { Point rest, delta; };
struct MovingContour { std::vector<MovingPoint> points; bool closed{}; };
struct MovingShape {
  std::vector<MovingContour> contours;
  FillRule fill{FillRule::non_zero};
  bool filled{};
  double radius{};
};
inline Point position(const MovingPoint& p,double t,Point shift={}) { return add(add(p.rest,mul(p.delta,t)),shift); }
inline MovingShape moving_shape(const SliceExtendPlan& plan,bool filled,double radius) {
  MovingShape shape; shape.filled=filled; shape.radius=radius; shape.fill=plan.input->fill_rule;
  Point a{},b{},first_a{},first_b{};
  for (std::size_t i=0;i<plan.rest->elements.size();++i) {
    const auto& from=plan.rest->elements[i]; const auto& to=plan.target->elements[i];
    if (from.verb==PathVerb::move) {
      a=first_a=from.points[0]; b=first_b=to.points[0];
      shape.contours.push_back({{{a,sub(b,a)}}}); continue;
    }
    if (shape.contours.empty()) return {};
    const auto p=cubic(a,first_a,from), q=cubic(b,first_b,to);
    const auto sample=[&](auto&& self,double low,double high,unsigned depth)->bool {
      const auto pa=at(p,low),pb=at(p,high),qa=at(q,low),qb=at(q,high);
      double error{};
      for (const double t:{.25,.5,.75}) {
        error=std::max({error,length(sub(at(p,std::lerp(low,high,t)),mix(pa,pb,t))),
            length(sub(at(q,std::lerp(low,high,t)),mix(qa,qb,t)))});
      }
      if (error>.02) {
        if (depth==20) return false;
        return self(self,low,(low+high)*.5,depth+1)&&self(self,(low+high)*.5,high,depth+1);
      }
      if (shape.contours.back().points.size()>=32768) return false;
      shape.contours.back().points.push_back({pb,sub(qb,pb)}); return true;
    };
    if (!sample(sample,0,1,0)) return {};
    shape.contours.back().closed|=from.verb==PathVerb::close; a=p[3]; b=q[3];
  }
  return shape;
}
inline bool contains(const MovingShape& shape,Point p,double t,Point shift={}) {
  if (!shape.filled) return false;
  int winding{};
  for (const auto& contour:shape.contours) if (contour.closed)
    for (std::size_t i=1;i<contour.points.size();++i) {
      const auto a=position(contour.points[i-1],t,shift), b=position(contour.points[i],t,shift);
      if (a.y<=p.y && b.y>p.y && cross(sub(b,a),sub(p,a))>0) ++winding;
      if (a.y>p.y && b.y<=p.y && cross(sub(b,a),sub(p,a))<0) --winding;
    }
  return shape.fill==FillRule::even_odd ? (std::abs(winding)%2)!=0 : winding!=0;
}
inline double clearance(const MovingShape& a,const MovingShape& b,double t,Point sa={},Point sb={}) {
  double best=std::numeric_limits<double>::infinity();
  for (const auto& ca:a.contours) for (const auto& cb:b.contours) {
    for (const auto& p:ca.points) if (contains(b,position(p,t,sa),t,sb)) return 0;
    for (const auto& p:cb.points) if (contains(a,position(p,t,sb),t,sa)) return 0;
    for (std::size_t i=1;i<ca.points.size();++i) for (std::size_t j=1;j<cb.points.size();++j) {
      const auto p=position(ca.points[i-1],t,sa), q=position(ca.points[i],t,sa);
      const auto r=position(cb.points[j-1],t,sb), s=position(cb.points[j],t,sb);
      if (intersects(p,q,r,s)) return 0;
      best=std::min({best,point_segment_distance(p,r,s),point_segment_distance(q,r,s),
          point_segment_distance(r,p,q),point_segment_distance(s,p,q)});
    }
  }
  return std::max(0.0,best-a.radius-b.radius);
}
// Exact first collinearity events for linearly moving edge endpoints. Together
// with paired curve subdivision this checks swept motion, not just its final pose.
inline double edge_contact(MovingPoint a,MovingPoint b,MovingPoint p,double cutoff) {
  const auto d=sub(b.rest,a.rest), v=sub(b.delta,a.delta);
  const auto r=sub(p.rest,a.rest), w=sub(p.delta,a.delta);
  const double aa=cross(v,w), bb=cross(d,w)+cross(v,r), cc=cross(d,r);
  double result=cutoff;
  const auto test=[&](double t) {
    if (t<=1e-8 || t>result) return;
    const auto start=position(a,t), end=position(b,t), point=position(p,t);
    const auto delta=sub(end,start); const double square=dot(delta,delta);
    if (square<1e-20) return;
    const double along=dot(sub(point,start),delta)/square;
    if (along>=-1e-8 && along<=1+1e-8 && point_segment_distance(point,start,end)<1e-6) result=t;
  };
  const double epsilon=1e-12*std::max({1.0,std::abs(aa),std::abs(bb),std::abs(cc)});
  if (std::abs(aa)<epsilon) {
    if (std::abs(bb)>epsilon) test(-cc/bb);
    else if (std::abs(cc)<epsilon) for (const auto endpoint:{a,b}) {
      const auto relative=sub(p.rest,endpoint.rest), speed=sub(p.delta,endpoint.delta);
      if (std::abs(speed.x)>std::abs(speed.y) && std::abs(speed.x)>1e-12) test(-relative.x/speed.x);
      else if (std::abs(speed.y)>1e-12) test(-relative.y/speed.y);
    }
  } else {
    const double discriminant=bb*bb-4*aa*cc;
    if (discriminant>=0) {
      const double root=-.5*(bb+std::copysign(std::sqrt(discriminant),bb));
      if (std::abs(root)>epsilon) { test(root/aa); test(cc/root); }
      else test(-bb/(2*aa));
    }
  }
  return result;
}
inline double first_contact(const MovingShape& a,const MovingShape& b,double cutoff,bool self=false) {
  double result=cutoff;
  for (std::size_t c=0;c<a.contours.size();++c) for (std::size_t d=0;d<b.contours.size();++d) {
    if (self && d<c) continue;
    const auto& ca=a.contours[c].points; const auto& cb=b.contours[d].points;
    for (std::size_t i=1;i<ca.size();++i) for (std::size_t j=1;j<cb.size();++j) {
      if (self && c==d && j<=i) continue;
      const auto p=ca[i-1],q=ca[i],r=cb[j-1],s=cb[j];
      // Adjacent edges and the zero-length rest seams share source vertices.
      // Their contact is the authored connection, not an impending collision.
      if (self && (length(sub(p.rest,r.rest))<1e-8 || length(sub(p.rest,s.rest))<1e-8 ||
                   length(sub(q.rest,r.rest))<1e-8 || length(sub(q.rest,s.rest))<1e-8)) continue;
      if (intersects(p.rest,q.rest,r.rest,s.rest)) continue;
      const auto bounds=[&](MovingPoint u,MovingPoint v) {
        const auto end_u=position(u,result),end_v=position(v,result);
        return std::array{std::min({u.rest.x,v.rest.x,end_u.x,end_v.x}),
            std::max({u.rest.x,v.rest.x,end_u.x,end_v.x}),std::min({u.rest.y,v.rest.y,end_u.y,end_v.y}),
            std::max({u.rest.y,v.rest.y,end_u.y,end_v.y})};
      };
      const auto aa=bounds(p,q),bb=bounds(r,s);
      if (aa[1]<bb[0] || bb[1]<aa[0] || aa[3]<bb[2] || bb[3]<aa[2]) continue;
      result=std::min({result,edge_contact(p,q,r,result),edge_contact(p,q,s,result),
          edge_contact(r,s,p,result),edge_contact(r,s,q,result)});
    }
  }
  return result;
}
} // namespace vecto::core::slice_detail
