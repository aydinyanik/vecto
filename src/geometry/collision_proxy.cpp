#include "vecto/geometry/collision_proxy.hpp"
#include "vecto/geometry/soft_body_mesh.hpp"
#include "vecto/core/physics.hpp"
#include "constrained_delaunay.hpp"
#include "point_math.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace vecto::geometry {
namespace {
using namespace core;
constexpr std::size_t vertex_cap = 4096, piece_cap = 256;
constexpr double epsilon = 1e-9;
struct Edge { Point a, b; std::size_t region; };
struct Cancelled {};
void checkpoint(std::stop_token stop) { if (stop.stop_requested()) throw Cancelled{}; }
using point_math::cross;
using point_math::orientation;
using point_math::sub;
double distance(Point a, Point b) { return std::hypot(a.x-b.x,a.y-b.y); }
double area(const CollisionPolygon& p) {
  double result{};
  for (std::size_t i=1;i+1<p.size();++i) result += orientation(p[0],p[i],p[i+1]);
  return result*.5;
}
void clean(CollisionPolygon& p,double duplicate_tolerance=epsilon) {
  for (std::size_t i=0;p.size()>=3 && i<p.size();) {
    const auto a=p[(i+p.size()-1)%p.size()], b=p[i], c=p[(i+1)%p.size()];
    if (distance(a,b)<duplicate_tolerance ||
        (std::abs(orientation(a,b,c)) <= epsilon*std::max(1.,distance(a,c)) &&
         (b.x-a.x)*(c.x-b.x)+(b.y-a.y)*(c.y-b.y)>=0)) {
      p.erase(p.begin()+i); i=0;
    } else ++i;
  }
}
double segment_distance(Point p, Point a, Point b) {
  const auto d=sub(b,a); const double length=d.x*d.x+d.y*d.y;
  const double t=length>0 ? std::clamp(((p.x-a.x)*d.x+(p.y-a.y)*d.y)/length,0.,1.) : 0;
  return distance(p,{a.x+t*d.x,a.y+t*d.y});
}
void append(CollisionPolygon& points, Point p, std::size_t& count, std::size_t cap) {
  if (!std::isfinite(p.x) || !std::isfinite(p.y)) throw std::runtime_error("Nonfinite collision geometry");
  if (!points.empty() && distance(points.back(),p)<epsilon) return;
  if (++count>cap) throw std::runtime_error("Collision vertex limit exceeded; increase tolerance or choose Convex Hull");
  points.push_back(p);
}
void reduce_curve_samples(CollisionPolygon& points,std::size_t first) {
  constexpr double angle_step=5*std::numbers::pi/180;
  std::size_t next=first+1;double accumulated{},previous_turn{};
  for(std::size_t i=first+1;i+1<points.size();++i) {
    const auto incoming=sub(points[i],points[i-1]),outgoing=sub(points[i+1],points[i]);
    const double turn=std::atan2(cross(incoming,outgoing),incoming.x*outgoing.x+incoming.y*outgoing.y);
    accumulated+=std::abs(turn);
    if(accumulated>=angle_step || turn*previous_turn<0) {
      points[next++]=points[i];accumulated=0;
    }
    previous_turn=turn;
  }
  // Each authored curve endpoint survives, including joins and sharp corners.
  if(first+1<points.size()) {points[next++]=points.back();points.resize(next);}
}
void curve_support_samples(const std::vector<CanonicalPath>& regions,const std::vector<Edge>& edges,
                           double units,std::vector<Point>& samples,std::stop_token stop) {
  // A global interior grid can miss a rounded lobe. Its boundary samples then
  // form shallow, nearly cocircular ears even though the source is not thin.
  // Local curvature centers give the existing triangulator interior support;
  // it only inserts candidates inside the filled region, preserving holes.
  const double spacing=.006*units;
  const auto support=[&](Point a,Point middle,Point b) {
    const auto u=sub(middle,a),v=sub(b,a);
    const double uu=u.x*u.x+u.y*u.y,vv=v.x*v.x+v.y*v.y,det=2*cross(u,v);
    if(std::abs(det)<=epsilon*std::max(1.,uu+vv))return;
    const Point center{a.x+(uu*v.y-vv*u.y)/det,a.y+(u.x*vv-v.x*uu)/det};
    if(!std::isfinite(center.x)||!std::isfinite(center.y)||std::hypot(center.x,center.y)/units>1000)return;
    if(std::ranges::any_of(samples,[&](Point p){return distance(p,center)<spacing;}) ||
       std::ranges::any_of(edges,[&](const Edge& e){return segment_distance(center,e.a,e.b)<spacing;}))return;
    samples.push_back(center);
  };
  for(const auto& region:regions) {
    Point cursor{},start{};
    for(const auto& e:region.elements) {
      checkpoint(stop);
      if(e.verb==PathVerb::move){cursor=start=e.points[0];}
      else if(e.verb==PathVerb::line)cursor=e.points[0];
      else if(e.verb==PathVerb::cubic) {
        support(cursor,{(cursor.x+3*e.points[0].x+3*e.points[1].x+e.points[2].x)/8,
                        (cursor.y+3*e.points[0].y+3*e.points[1].y+e.points[2].y)/8},e.points[2]);
        cursor=e.points[2];
      } else if(e.verb==PathVerb::quadratic) {
        support(cursor,{(cursor.x+2*e.points[0].x+e.points[1].x)/4,
                        (cursor.y+2*e.points[0].y+e.points[1].y)/4},e.points[1]);
        cursor=e.points[1];
      } else if(e.verb==PathVerb::close)cursor=start;
    }
  }
}
void cubic(Point a, Point b, Point c, Point d, CollisionPolygon& points,
           double tolerance, std::size_t& count, std::size_t cap, std::stop_token stop,bool reduce_samples) {
  const auto first=points.size()-1;
  const auto is_flat = [&](const std::array<Point, 4>& p) {
    checkpoint(stop);
    return std::max(segment_distance(p[1],p[0],p[3]),segment_distance(p[2],p[0],p[3]))<=tolerance;
  };
  const auto emit_piece = [&](const std::array<Point, 4>& p) { append(points,p[3],count,cap); return true; };
  if (!point_math::subdivide_cubic(std::array{a,b,c,d},0,20,false,is_flat,emit_piece))
    throw std::runtime_error("Collision curve subdivision limit exceeded; increase tolerance");
  if(reduce_samples)reduce_curve_samples(points,first);
}
std::vector<Edge> flatten(const std::vector<CanonicalPath>& regions, double tolerance,
                         std::size_t& count, std::size_t cap, std::stop_token stop,
                         CanonicalPath* flattened=nullptr,bool reduce_samples=false) {
  std::vector<Edge> edges;
  for (std::size_t r=0;r<regions.size();++r) {
    CollisionPolygon points; bool active=false; Point cursor{};
    const auto flush=[&](bool closed) {
      if(flattened) {
        for(std::size_t i=0;i<points.size();++i)flattened->elements.push_back({i?PathVerb::line:PathVerb::move,{points[i],{},{}}});
        if(closed)flattened->elements.push_back({PathVerb::close,{}});
        points.clear();active=false;
      } else if(!closed)throw std::runtime_error("Open contours are unsupported; close the source Curve");
    };
    for (const auto& e : regions[r].elements) {
      checkpoint(stop);
      if (e.verb==PathVerb::move) {
        if (active) flush(false);
        active=true; cursor=e.points[0]; append(points,cursor,count,cap); continue;
      }
      if (!active) throw std::runtime_error("Invalid or open collision contour");
      if (e.verb==PathVerb::close) {
        if (points.size()>1 && distance(points.front(),points.back())<epsilon) points.pop_back();
        if(flattened){flush(true);continue;}
        // Expanded strokes can retain almost coincident seam vertices. Weld
        // below the flattening accuracy before they create tiny extra pieces.
        clean(points,reduce_samples ? std::max(epsilon,tolerance*.001) : epsilon);
        if (points.size()<3) throw std::runtime_error("Collision contour has no filled area");
        for (std::size_t i=0;i<points.size();++i) edges.push_back({points[i],points[(i+1)%points.size()],r});
        points.clear(); active=false;
      } else if (e.verb==PathVerb::line) {
        cursor=e.points[0]; append(points,cursor,count,cap);
      } else if (e.verb==PathVerb::quadratic) {
        const auto b=e.points[0], d=e.points[1];
        cubic(cursor,{cursor.x+(b.x-cursor.x)*2/3,cursor.y+(b.y-cursor.y)*2/3},
            {d.x+(b.x-d.x)*2/3,d.y+(b.y-d.y)*2/3},d,points,tolerance,count,cap,stop,reduce_samples); cursor=d;
      } else if (e.verb==PathVerb::cubic) {
        for (auto p : e.points) if (!std::isfinite(p.x)||!std::isfinite(p.y))
          throw std::runtime_error("Nonfinite collision geometry");
        cubic(cursor,e.points[0],e.points[1],e.points[2],points,tolerance,count,cap,stop,reduce_samples); cursor=e.points[2];
      } else throw std::runtime_error("Invalid collision path verb");
    }
    if (active) flush(false);
  }
  return edges;
}
CollisionPolygon hull(std::vector<Point> points) {
  std::ranges::sort(points,[](Point a,Point b){return a.x<b.x || (a.x==b.x && a.y<b.y);});
  points.erase(std::unique(points.begin(),points.end()),points.end());
  if (points.size()<3) return {};
  CollisionPolygon p;
  for (auto v:points) {
    while(p.size()>1 && orientation(p[p.size()-2],p.back(),v)<=epsilon) p.pop_back();
    p.push_back(v);
  }
  const auto lower=p.size();
  for (auto i=points.size()-1;i-->0;) {
    while(p.size()>lower && orientation(p[p.size()-2],p.back(),points[i])<=epsilon) p.pop_back();
    p.push_back(points[i]);
  }
  p.pop_back(); return p;
}
// Merge only along a shared edge, and only if convex-hull area equals union area.
// This removes artificial slab seams without filling concavities or holes.
void merge_pieces(std::vector<CollisionPolygon>& pieces, std::stop_token stop, double minimum_turn=0) {
  for(std::size_t i=0;i<pieces.size();++i) {
    checkpoint(stop);
    for(std::size_t j=i+1;j<pieces.size();) {
      bool shared=false;
      for(std::size_t a=0;a<pieces[i].size();++a) for(std::size_t b=0;b<pieces[j].size();++b) {
        const auto p=pieces[i][a],q=pieces[i][(a+1)%pieces[i].size()],
                   r=pieces[j][b],s=pieces[j][(b+1)%pieces[j].size()];
        if(std::abs(orientation(p,q,r))>epsilon*std::max(1.,distance(p,q)) ||
           std::abs(orientation(p,q,s))>epsilon*std::max(1.,distance(p,q))) continue;
        const bool x=std::abs(p.x-q.x)>std::abs(p.y-q.y);
        const auto [low1,high1]=std::minmax(x?p.x:p.y,x?q.x:q.y);
        const auto [low2,high2]=std::minmax(x?r.x:r.y,x?s.x:s.y);
        if(std::min(high1,high2)-std::max(low1,low2)>epsilon) shared=true;
      }
      if(!shared) {++j;continue;}
      auto points=pieces[i]; points.insert(points.end(),pieces[j].begin(),pieces[j].end());
      auto merged=hull(std::move(points));
      const double sum=area(pieces[i])+area(pieces[j]);
      bool usable=true;
      for(std::size_t v=0;v<merged.size();++v)
        usable=usable && segment_distance(merged[v],merged[(v+merged.size()-1)%merged.size()],merged[(v+1)%merged.size()])>minimum_turn;
      if(usable && merged.size()<=64 && std::abs(area(merged)-sum)<=std::max(1.,sum)*1e-10) {
        pieces[i]=std::move(merged);pieces.erase(pieces.begin()+j);j=i+1;
      } else ++j;
    }
  }
}
double y_at(const Edge& edge,double x) {return edge.a.y+(x-edge.a.x)*(edge.b.y-edge.a.y)/(edge.b.x-edge.a.x);}
std::vector<CollisionPolygon> decompose(const std::vector<Edge>& edges,
    const std::vector<CanonicalPath>& regions,std::stop_token stop) {
  std::vector<double> cuts;
  for(const auto& e:edges) cuts.push_back(e.a.x);
  std::size_t work{};
  for(std::size_t i=0;i<edges.size();++i) {
    checkpoint(stop);
    for(std::size_t j=i+1;j<edges.size();++j) {
      if (++work>8'400'000) throw std::runtime_error("Collision intersection work limit exceeded; choose Convex Hull");
      const auto& a=edges[i];const auto& b=edges[j];
      if(std::max(a.a.x,a.b.x)<std::min(b.a.x,b.b.x) || std::max(b.a.x,b.b.x)<std::min(a.a.x,a.b.x) ||
         std::max(a.a.y,a.b.y)<std::min(b.a.y,b.b.y) || std::max(b.a.y,b.b.y)<std::min(a.a.y,a.b.y)) continue;
      const auto u=sub(a.b,a.a),v=sub(b.b,b.a),w=sub(b.a,a.a); const double det=cross(u,v);
      if(std::abs(det)<1e-14) continue;
      const double t=cross(w,v)/det,s=cross(w,u)/det;
      if(t>0 && t<1 && s>0 && s<1) cuts.push_back(a.a.x+t*u.x);
      if(cuts.size()>16384) throw std::runtime_error("Collision intersection limit exceeded; choose Convex Hull");
    }
  }
  std::ranges::sort(cuts);
  cuts.erase(std::unique(cuts.begin(),cuts.end(),[](double a,double b){return std::abs(a-b)<epsilon;}),cuts.end());
  struct Crossing {double y;std::size_t edge;};
  std::vector<CollisionPolygon> pieces;
  for(std::size_t k=1;k<cuts.size();++k) {
    checkpoint(stop);const double left=cuts[k-1],right=cuts[k],x=(left+right)*.5;
    std::vector<Crossing> crossings;
    for(std::size_t i=0;i<edges.size();++i) {
      const auto& e=edges[i];
      if(x>std::min(e.a.x,e.b.x) && x<std::max(e.a.x,e.b.x)) crossings.push_back({y_at(e,x),i});
    }
    std::ranges::sort(crossings,[](auto a,auto b){return a.y<b.y || (a.y==b.y && a.edge<b.edge);});
    std::vector<int> winding(regions.size()); bool inside=false;std::size_t lower{};
    for(std::size_t i=0;i<crossings.size();) {
      const auto boundary=crossings[i].edge;const double y=crossings[i].y;
      do {const auto& e=edges[crossings[i].edge];winding[e.region]+=e.b.x>e.a.x ? 1:-1;++i;}
      while(i<crossings.size() && std::abs(crossings[i].y-y)<epsilon);
      bool filled=false;
      for(std::size_t r=0;r<regions.size();++r)
        filled=filled || (regions[r].fill_rule==FillRule::even_odd ? winding[r]%2!=0 : winding[r]!=0);
      if(!inside && filled) lower=boundary;
      if(inside && !filled) {
        CollisionPolygon p{{left,y_at(edges[lower],left)},{right,y_at(edges[lower],right)},
                           {right,y_at(edges[boundary],right)},{left,y_at(edges[boundary],left)}};
        clean(p);
        if(p.size()>=3 && area(p)>epsilon*epsilon) pieces.push_back(std::move(p));
        if(pieces.size()>1024) throw std::runtime_error("Collision decomposition work limit exceeded; choose Convex Hull");
      }
      inside=filled;
    }
    if(inside) throw std::runtime_error("Collision winding did not close");
  }
  merge_pieces(pieces,stop);return pieces;
}
} // namespace
core::CanonicalPath flatten_soft_body_path(const core::CanonicalPath& path,double tolerance,std::stop_token stop) {
  if(!std::isfinite(tolerance)||tolerance<=0)throw std::runtime_error("Invalid Soft Body tolerance");
  try {
    core::CanonicalPath result;result.fill_rule=path.fill_rule;std::size_t count{};
    flatten({path},tolerance,count,4096,stop,&result);return result;
  } catch(const Cancelled&) {throw std::runtime_error("Soft Body construction cancelled");}
}
std::vector<std::vector<core::Point>> flatten_collision_boundaries(const core::CanonicalPath& path,
    double tolerance,std::stop_token stop) {
  if(!std::isfinite(tolerance)||tolerance<=0)throw std::runtime_error("Invalid Soft Body tolerance");
  try {
    std::size_t count{};const auto edges=flatten({path},tolerance,count,4096,stop);
    std::vector<std::vector<core::Point>> contours;std::vector<core::Point> contour;
    for(const auto& edge:edges) {
      contour.push_back(edge.a);
      if(edge.b==contour.front()){contours.push_back(std::move(contour));contour.clear();}
    }
    return contours;
  } catch(const Cancelled&) {throw std::runtime_error("Soft Body construction cancelled");}
}
CollisionProxy build_collision_proxy(const std::vector<core::CanonicalPath>& regions,
    double tolerance,double units,core::CollisionShapeMode mode,std::stop_token stop) {
  CollisionProxy result;
  try {
    checkpoint(stop);
    if(!std::isfinite(tolerance)||tolerance<=0||!std::isfinite(units)||units<1||regions.size()>4096)
      throw std::runtime_error("Invalid collision tolerance, units or region count");
    if(mode!=CollisionShapeMode::filled_region && mode!=CollisionShapeMode::convex_hull)
      throw std::runtime_error("Invalid collision shape mode");
    // Hull mode has a separate bounded sampling budget for complex source paths.
    const auto edges=flatten(regions,tolerance,result.flattened_vertices,
        mode==CollisionShapeMode::convex_hull ? 65536 : vertex_cap,stop,nullptr,true);
    for(const auto& e:edges) if(std::hypot(e.a.x,e.a.y)/units>1000)
      throw std::runtime_error("Collision geometry exceeds metric extents; adjust physics units");
    if(mode==CollisionShapeMode::convex_hull) {
      std::vector<Point> points;for(const auto& e:edges) points.push_back(e.a);
      const auto p=hull(std::move(points));
      // Fan sectors share boundaries only and preserve a hull with >8 vertices.
      for(std::size_t i=1;i+1<p.size();) {
        CollisionPolygon piece{p[0]};const auto last=std::min(i+6,p.size()-1);
        for(auto j=i;j<=last;++j) piece.push_back(p[j]);
        result.pieces.push_back(std::move(piece));i=last;
      }
    } else {
      std::vector<CollisionPolygon> rings;
      for(const auto& e:edges) {
        if(rings.empty() || (!rings.back().empty() && rings.back().front()==e.a))rings.emplace_back();
        rings.back().push_back(e.a);
        if(e.b==rings.back().front())rings.emplace_back();
      }
      if(!rings.empty()&&rings.back().empty())rings.pop_back();
      const bool curved=std::ranges::any_of(regions,[](const auto& path){
        return std::ranges::any_of(path.elements,[](const auto& e){return e.verb==PathVerb::cubic||e.verb==PathVerb::quadratic;});
      });
      std::vector<Point> interior;
      if(curved && !edges.empty()) {
        double x0=edges[0].a.x,x1=x0,y0=edges[0].a.y,y1=y0;
        for(const auto& e:edges){x0=std::min(x0,e.a.x);x1=std::max(x1,e.a.x);y0=std::min(y0,e.a.y);y1=std::max(y1,e.a.y);}
        const double step=std::max(units*.02,std::min(x1-x0,y1-y0));
        const int columns=std::clamp(int(std::ceil((x1-x0)/step)),1,32);
        const int rows=std::clamp(int(std::ceil((y1-y0)/step)),1,32);
        for(int y=0;y<rows;++y)for(int x=0;x<columns;++x)
          interior.push_back({x0+(x+.5)*(x1-x0)/columns,y0+(y+.5)*(y1-y0)/rows});
        curve_support_samples(regions,edges,units,interior,stop);
      }
      if(regions.size()==1 && constrained_delaunay(rings,regions.front().fill_rule,interior,result.pieces,stop)) {
        // Steiner samples prevent smooth high-aspect boundaries from producing
        // tiny cocircular ears. Keep this quality mesh instead of merging away
        // the interior support points and recreating those slivers.
        if(!curved)merge_pieces(result.pieces,stop);
      }
      else result.pieces=decompose(edges,regions,stop);
    }
    // A smooth convex boundary can have consecutive vertices closer to collinear
    // than Box2D's hull validation slop. Preserve those boundary samples exactly
    // by using center fans, instead of allowing the adapter to weld them away.
    std::vector<CollisionPolygon> usable_pieces;
    for(auto& p:result.pieces) {
      bool split=p.size()>8;
      for(std::size_t i=0;i<p.size();++i)
        split=split || segment_distance(p[i],p[(i+p.size()-1)%p.size()],p[(i+1)%p.size()])<=.006*units;
      if(split && p.size()>3) {
        Point center{};for(auto v:p){center.x+=v.x/p.size();center.y+=v.y/p.size();}
        for(std::size_t i=0;i<p.size();++i)usable_pieces.push_back({center,p[i],p[(i+1)%p.size()]});
      } else usable_pieces.push_back(std::move(p));
    }
    result.pieces=std::move(usable_pieces);
    if(result.pieces.empty()) throw std::runtime_error("Collision region is empty or has no filled area");
    if(result.pieces.size()>piece_cap) throw std::runtime_error("Collision exceeds 256 convex pieces; increase tolerance or choose Convex Hull");
    for(const auto& p:result.pieces) {
      const double a=area(p);result.area+=a;
      if(p.size()<3||p.size()>8||a/(units*units)<1e-8)
        throw std::runtime_error("Collision has a feature too thin for the solver; adjust tolerance or units");
      for(std::size_t i=0;i<p.size();++i)
        if(distance(p[i],p[(i+1)%p.size()])/units<.0025)
          throw std::runtime_error("Collision has edges too short for the solver; increase tolerance or adjust units");
    }
  } catch(const Cancelled&) {result.pieces.clear();result.area=0;result.cancelled=true;}
    catch(const std::exception& e) {result.pieces.clear();result.area=0;result.diagnostic=e.what();}
  return result;
}
} // namespace vecto::geometry
