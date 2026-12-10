#include "flip_fluid_boundaries.hpp"
#include "flip_fluid_internal.hpp"
#include <algorithm>
#include <limits>

namespace vecto::physics::flip {
bool contains(const BoundaryPolygon& polygon,Point p,double margin) {
  for(std::size_t i=0;i<polygon.vertices.size();++i) {
    const auto a=polygon.vertices[i].position;
    const auto edge=sub(polygon.vertices[(i+1)%polygon.vertices.size()].position,a);
    if(cross(edge,sub(p,a)) < -margin*length(edge))return false;
  }
  return polygon.vertices.size()>=3;
}
bool intersects(const BoundaryPolygon& polygon,Point a,Point b,double& first,double& last) {
  first=0;last=1;
  for(std::size_t i=0;i<polygon.vertices.size();++i) {
    const auto origin=polygon.vertices[i].position;
    const auto edge=sub(polygon.vertices[(i+1)%polygon.vertices.size()].position,origin);
    const double start=cross(edge,sub(a,origin)),delta=cross(edge,sub(b,a));
    if(std::abs(delta)<1e-15) {if(start<0)return false;continue;}
    const double t=-start/delta;
    if(delta>0)first=std::max(first,t);else last=std::min(last,t);
    if(first>=last)return false;
  }
  return first<last;
}
std::vector<BoundaryPolygon> predict_boundaries(const Boundaries& input,double dt) {
  auto polygons=input.polygons;
  for(auto& polygon:polygons)for(auto& vertex:polygon.vertices) {
    const auto& body=input.bodies[vertex.body];
    vertex.position=add(add(body.center,mul(body.velocity.linear,dt)),
        rotate(sub(vertex.position,body.center),std::atan(body.velocity.angular*dt)));
  }
  return polygons;
}
std::vector<BoundaryBounds> swept_boundary_bounds(std::span<const BoundaryPolygon> before,
                                                 std::span<const BoundaryPolygon> after) {
  std::vector<BoundaryBounds> result;result.reserve(after.size());
  for(std::size_t i=0;i<after.size();++i) {
    BoundaryBounds bounds{after[i].vertices.front().position,after[i].vertices.front().position};
    const auto include=[&](const BoundaryPolygon& polygon) {
      for(const auto& vertex:polygon.vertices) {
        bounds.low={std::min(bounds.low.x,vertex.position.x),std::min(bounds.low.y,vertex.position.y)};
        bounds.high={std::max(bounds.high.x,vertex.position.x),std::max(bounds.high.y,vertex.position.y)};
      }
    };
    include(after[i]);if(i<before.size())include(before[i]);result.push_back(bounds);
  }
  return result;
}
bool contains(const BoundaryBounds& bounds,Point p,double margin) {
  return p.x>=bounds.low.x-margin&&p.x<=bounds.high.x+margin&&
         p.y>=bounds.low.y-margin&&p.y<=bounds.high.y+margin;
}
namespace {
// Continuous segment/line intersection with both endpoints moving linearly.
// Roots are filtered against the finite segment, so thin ropes cannot be skipped.
double crossing(Point p,Point q,Point a,Point b,Point c,Point d) {
  const auto r=sub(p,a),v=sub(sub(q,p),sub(c,a)),e=sub(b,a),w=sub(sub(d,c),e);
  const double A=cross(v,w),B=cross(r,w)+cross(v,e),C=cross(r,e);
  std::array<double,2> roots{2,2};
  if(std::abs(A)<1e-15) {if(std::abs(B)>1e-15)roots[0]=-C/B;}
  else if(const double discriminant=B*B-4*A*C;discriminant>=0) {
    const double u=-.5*(B+std::copysign(std::sqrt(discriminant),B));
    roots={u/A,std::abs(u)>1e-30?C/u:2};
  }
  double hit=2;
  for(double t:roots)if(t>=0&&t<=1) {
    const auto edge=add(e,mul(w,t)),relative=add(r,mul(v,t));
    const double norm=dot(edge,edge);if(norm<1e-24)continue;
    const double s=dot(relative,edge)/norm;
    // CCW solid is on the left. Only entry crossings constrain transport.
    const double rate=cross(edge,sub(v,mul(w,s)));
    if(s>=-1e-8&&s<=1+1e-8&&rate>0)hit=std::min(hit,t);
  }
  return hit;
}
// Ascending candidate pieces for a box: the index's superset, or every piece.
// Each caller passes its own per-thread buffer; these queries run per particle.
struct Candidates {
  const BoundaryIndex* index;std::size_t count;std::vector<std::uint32_t>& pieces;
  void query(Point low,Point high) {
    if(index)index->query(low,high,pieces);
    else {pieces.resize(count);for(std::size_t n=0;n<count;++n)pieces[n]=std::uint32_t(n);}
  }
};
bool covered_at(Point point,double time,std::size_t exclude,
                std::span<const BoundaryPolygon> before,std::span<const BoundaryPolygon> after,
                std::span<const BoundaryBounds> bounds,const BoundaryIndex* index) {
  thread_local std::vector<std::uint32_t> buffer;
  Candidates near{index,after.size(),buffer};near.query(point,point);
  for(const std::size_t n:near.pieces)if(n!=exclude&&contains(bounds[n],point,0)) {
    const auto& polygon=after[n];bool inside=true;
    const auto vertex=[&](std::size_t i) {
      const auto end=polygon.vertices[i].position;
      return n<before.size()&&before[n].vertices.size()==polygon.vertices.size()?
          add(mul(before[n].vertices[i].position,1-time),mul(end,time)):end;
    };
    for(std::size_t i=0;i<polygon.vertices.size();++i) {
      const auto a=vertex(i),b=vertex((i+1)%polygon.vertices.size());
      if(cross(sub(b,a),sub(point,a))<0){inside=false;break;}
    }
    if(inside)return true;
  }
  return false;
}
Point project_union(Point point,std::span<const BoundaryPolygon> polygons,
                    std::span<const BoundaryBounds> bounds,double epsilon,bool& corrected,const BoundaryIndex* index,
                    const Settings* tank) {
  thread_local std::vector<std::uint32_t> buffer;
  Candidates near{index,polygons.size(),buffer};
  const auto occupied=[&](Point p) {
    if(tank&&clamp_to_tank(*tank,p,epsilon)!=p)return true;
    near.query(p,p);
    for(const std::size_t n:near.pieces)
      if(contains(bounds[n],p,0)&&contains(polygons[n],p,-epsilon*.1))return true;
    return false;
  };
  if(!occupied(point))return point;
  Point result=point;double best=std::numeric_limits<double>::max();
  for(std::size_t n=0;n<polygons.size();++n) {
    const auto& polygon=polygons[n];
    for(std::size_t i=0;i<polygon.vertices.size();++i) {
      const auto origin=polygon.vertices[i].position;
      const auto edge=sub(polygon.vertices[(i+1)%polygon.vertices.size()].position,origin);
      const double norm=dot(edge,edge);if(norm<1e-24)continue;
      const Point outward=mul(Point{edge.y,-edge.x},epsilon/std::sqrt(norm));
      const auto a=add(origin,outward),b=add(a,edge);
      const double parameter=dot(sub(point,a),edge)/norm;
      const auto closest=add(a,mul(edge,std::clamp(parameter,0.,1.)));
      if(dot(sub(closest,point),sub(closest,point))>=best)continue;
      // Convex decomposition seams are not collision surfaces. Subtract the
      // portions covered by other pieces before choosing the nearest exit.
      std::vector<std::pair<double,double>> covered;std::vector<double> cuts{0,1};
      for(std::size_t other=0;other<polygons.size();++other)if(other!=n) {
        const auto& box=bounds[other];
        if(std::max(a.x,b.x)<box.low.x||std::min(a.x,b.x)>box.high.x||
           std::max(a.y,b.y)<box.low.y||std::min(a.y,b.y)>box.high.y)continue;
        double first{},last{};if(intersects(polygons[other],a,b,first,last)) {
          covered.emplace_back(first,last);cuts.push_back(first);cuts.push_back(last);
        }
      }
      std::ranges::sort(cuts);
      for(std::size_t c=1;c<cuts.size();++c) {
        const double middle=(cuts[c-1]+cuts[c])*.5;
        if(std::ranges::any_of(covered,[&](auto interval){return middle>=interval.first&&middle<=interval.second;}))continue;
        const auto candidate=add(a,mul(edge,std::clamp(parameter,cuts[c-1],cuts[c])));
        const double distance=dot(sub(candidate,point),sub(candidate,point));
        if(distance<best&&!occupied(candidate)){result=candidate;best=distance;}
      }
    }
  }
  if(best<std::numeric_limits<double>::max())corrected=true;
  return result;
}
}
Point sweep_boundaries(Point start,Point end,std::span<const BoundaryPolygon> before,
                        std::span<const BoundaryPolygon> after,std::span<const BoundaryBounds> bounds,
                        double epsilon,bool& corrected,const BoundaryIndex* index,const Settings* tank) {
  thread_local std::vector<std::uint32_t> buffer;
  Candidates near{index,after.size(),buffer};
  const auto refresh=[&] {
    near.query({std::min(start.x,end.x)-epsilon,std::min(start.y,end.y)-epsilon},
               {std::max(start.x,end.x)+epsilon,std::max(start.y,end.y)+epsilon});
  };
  for(int pass=0;pass<4;++pass) {
    bool changed=false;refresh();
    for(std::size_t at=0;at<near.pieces.size();++at) {
      const std::size_t n=near.pieces[at];
      // Every moving edge lies within its endpoint bounds. Reject disjoint
      // particle sweeps before the exact crossing and containment predicates.
      // Recompute the particle bounds after each correction; a neighbouring
      // piece may then become relevant. Stable piece order preserves replay.
      const auto& box=bounds[n];
      if(std::max(start.x,end.x)<box.low.x-epsilon||std::min(start.x,end.x)>box.high.x+epsilon||
         std::max(start.y,end.y)<box.low.y-epsilon||std::min(start.y,end.y)>box.high.y+epsilon)continue;
      const auto& polygon=after[n];
      double hit=2;std::size_t side{};
      if(n<before.size()&&before[n].vertices.size()==polygon.vertices.size())
        for(std::size_t i=0;i<polygon.vertices.size();++i) {
          const auto j=(i+1)%polygon.vertices.size();
          const double t=crossing(start,end,before[n].vertices[i].position,before[n].vertices[j].position,
                                   polygon.vertices[i].position,polygon.vertices[j].position);
          if(t<=1&&t<hit) {
            const auto a=add(mul(before[n].vertices[i].position,1-t),mul(polygon.vertices[i].position,t));
            const auto b=add(mul(before[n].vertices[j].position,1-t),mul(polygon.vertices[j].position,t));
            const auto edge=sub(b,a);
            const auto probe=add(add(start,mul(sub(end,start),t)),mul(Point{edge.y,-edge.x},epsilon/std::max(length(edge),1e-15)));
            if(!covered_at(probe,t,n,before,after,bounds,index)){hit=t;side=i;}
          }
        }
      if(hit>1)continue;
      const auto a=polygon.vertices[side].position,e=sub(polygon.vertices[(side+1)%polygon.vertices.size()].position,a);
      const Point normal=mul(Point{e.y,-e.x},1/std::max(length(e),1e-15));
      const double distance=dot(sub(end,a),normal);
      if(distance<epsilon) {
        end=add(end,mul(normal,epsilon-distance));changed=corrected=true;
        // The moved sweep may reach other pieces; continue after this one.
        refresh();at=std::size_t(std::ranges::upper_bound(near.pieces,std::uint32_t(n))-near.pieces.begin())-1;
      }
    }
    if(!changed)break;
  }
  if(tank)end=clamp_to_tank(*tank,end,epsilon);
  return project_union(end,after,bounds,epsilon,corrected,index,tank);
}
} // namespace vecto::physics::flip
