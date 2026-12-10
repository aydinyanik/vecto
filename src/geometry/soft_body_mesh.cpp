#include "vecto/geometry/soft_body_mesh.hpp"
#include "constrained_delaunay.hpp"
#include "point_math.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>

namespace vecto::geometry {
namespace {
using point_math::orientation;
void simplify_contour(RegionRing& points,double tolerance) {
  if(points.size()<4)return;
  std::size_t opposite=1;
  for(std::size_t i=2;i<points.size();++i)
    if(std::hypot(points[i].x-points[0].x,points[i].y-points[0].y)>
       std::hypot(points[opposite].x-points[0].x,points[opposite].y-points[0].y))opposite=i;
  points.push_back(points.front());
  std::vector<bool> keep(points.size());keep[0]=keep[opposite]=keep.back()=true;
  std::vector<std::pair<std::size_t,std::size_t>> spans{{0,opposite},{opposite,points.size()-1}};
  while(!spans.empty()) {
    const auto [a,b]=spans.back();spans.pop_back();const auto p=points[a],q=points[b];
    const double dx=q.x-p.x,dy=q.y-p.y,length2=dx*dx+dy*dy;
    double farthest=tolerance;std::size_t split=a;
    for(auto i=a+1;i<b;++i) {
      const auto v=points[i];const double t=length2>0?std::clamp(((v.x-p.x)*dx+(v.y-p.y)*dy)/length2,0.,1.):0;
      const double distance=std::hypot(v.x-p.x-t*dx,v.y-p.y-t*dy);
      if(distance>farthest){farthest=distance;split=i;}
    }
    if(split!=a){keep[split]=true;spans.push_back({a,split});spans.push_back({split,b});}
  }
  RegionRing result;
  for(std::size_t i=0;i+1<points.size();++i)if(keep[i])result.push_back(points[i]);
  points.pop_back();if(result.size()>=3)points=std::move(result);
}
}
SoftBodyMesh build_soft_body_mesh(const core::CanonicalPath& path,double tolerance,double resolution,std::stop_token stop) {
  if(!std::isfinite(resolution)||resolution<8||resolution>128)throw std::runtime_error("Invalid Soft Body mesh resolution");
  auto normalized=core::normalize_canonical_fill(path);
  if(!normalized.path)throw std::runtime_error("Soft Body filled geometry could not be resolved");
  auto contours=flatten_collision_boundaries(*normalized.path,tolerance*.2,stop);
  // Flattening near tangent/self-intersecting curves can introduce tiny straight
  // edge crossings. Resolve the disposable polygonal fill as well as the curves.
  core::CanonicalPath polygon;polygon.fill_rule=normalized.path->fill_rule;
  for(auto& contour:contours) {
    const double grid=tolerance*.2;
    for(auto& p:contour)p={std::round(p.x/grid)*grid,std::round(p.y/grid)*grid};
    // Flattening + grid conditioning + chord reduction stay within the authored
    // tolerance (.2 + sqrt(2)*.1 + .6). Avoid unresolvable sub-tolerance slivers.
    simplify_contour(contour,tolerance*.6);
    for(std::size_t i=0;i<contour.size();++i) {
      polygon.elements.push_back({i?core::PathVerb::line:core::PathVerb::move,{contour[i],{},{}}});
    }
    polygon.elements.push_back({core::PathVerb::close,{}});
  }
  normalized=core::normalize_canonical_fill(polygon);
  if(!normalized.path)throw std::runtime_error("Soft Body polygonal fill could not be resolved");
  const auto& filled=*normalized.path;contours=flatten_collision_boundaries(filled,tolerance,stop);
  if(contours.empty())throw std::runtime_error("Soft Body has no filled area");
  // Condition triangulation independently of distance from the artboard origin.
  const auto origin=contours.front().front();
  double minx{},miny{},maxx{},maxy{},perimeter{};
  for(auto& contour:contours)for(auto& p:contour) {
    p.x-=origin.x;p.y-=origin.y;
    minx=std::min(minx,p.x);maxx=std::max(maxx,p.x);miny=std::min(miny,p.y);maxy=std::max(maxy,p.y);
  }
  for(const auto& contour:contours)for(std::size_t i=0;i<contour.size();++i) {
    const auto a=contour[i],b=contour[(i+1)%contour.size()];perimeter+=std::hypot(b.x-a.x,b.y-a.y);
  }
  const double extent=std::max(maxx-minx,maxy-miny),spacing=perimeter/resolution;
  if(!std::isfinite(extent)||extent<=1e-6||spacing<=1e-6)
    throw std::runtime_error("Soft Body has no finite filled area");
  RegionRing boundary;std::vector<std::size_t> boundary_ends;
  for(const auto& contour:contours) {
    for(std::size_t i=0;i<contour.size();++i) {
      const auto a=contour[i],b=contour[(i+1)%contour.size()];
      const auto count=std::max(1,int(std::ceil(std::hypot(b.x-a.x,b.y-a.y)/spacing)));
      for(int j=0;j<count;++j)boundary.push_back({a.x+(b.x-a.x)*j/count,a.y+(b.y-a.y)*j/count});
    }
    boundary_ends.push_back(boundary.size());
  }
  if(boundary.size()>512)throw std::runtime_error("Soft Body exceeds the 512 boundary-node budget");
  const auto visit_edges=[&](auto&& visitor) {
    std::size_t begin{};
    for(auto end:boundary_ends) {
      for(auto i=begin;i<end;++i)visitor(boundary[i],boundary[i+1==end?begin:i+1]);
      begin=end;
    }
  };
  // Earcut may omit collinear boundary vertices. Reinserting them through the
  // existing constrained triangulator splits incident edges without T junctions.
  auto samples=boundary;
  const double grid=extent/std::max(2.,std::sqrt(resolution*.5));
  for(double y=miny+grid*.5;y<maxy;y+=grid)for(double x=minx+grid*.5;x<maxx;x+=grid) {
    const core::Point p{x,y};double nearest=extent;
    visit_edges([&](auto a,auto b) {
      const double dx=b.x-a.x,dy=b.y-a.y,s=dx*dx+dy*dy;
      const double t=s?std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/s,0.,1.):0.;
      nearest=std::min(nearest,std::hypot(p.x-a.x-t*dx,p.y-a.y-t*dy));
    });
    if(nearest>spacing*.6)samples.push_back(p);
  }
  std::vector<RegionRing> triangles;
  if(!constrained_delaunay(contours,filled.fill_rule,samples,triangles,stop)||triangles.empty())
    throw std::runtime_error(stop.stop_requested()?"Soft Body construction cancelled":"Soft Body requires a simple nonintersecting filled region");
  // Refine thin boundary ears before handing them to a contact solver. A long
  // boundary-only triangle can otherwise fold when its three disks hit a floor.
  // Circumcenters reuse the same constrained triangulator and leave the authored
  // outline intact; rejected/outside candidates never alter the filled region.
  for(int pass=0;pass<3;++pass) {
    bool added=false;
    for(const auto& t:triangles) {
      if(!std::ranges::all_of(t,[&](auto p){return std::ranges::find(boundary,p)!=boundary.end();}))continue;
      const auto a=t[0],b=t[1],c=t[2];const double d=2*orientation(a,b,c);
      const double ab=(b.x-a.x)*(b.x-a.x)+(b.y-a.y)*(b.y-a.y);
      const double ac=(c.x-a.x)*(c.x-a.x)+(c.y-a.y)*(c.y-a.y);
      const double bc=(c.x-b.x)*(c.x-b.x)+(c.y-b.y)*(c.y-b.y);
      if(d<=1e-10||d>=.6*std::max({ab,ac,bc}))continue;
      const core::Point p{a.x+(ab*(c.y-a.y)-ac*(b.y-a.y))/d,
                          a.y+(ac*(b.x-a.x)-ab*(c.x-a.x))/d};
      int winding{};double nearest=extent;
      visit_edges([&](auto u,auto v) {
        if((u.y>p.y)!=(v.y>p.y)&&p.x<(v.x-u.x)*(p.y-u.y)/(v.y-u.y)+u.x)winding+=v.y>u.y?1:-1;
        const double dx=v.x-u.x,dy=v.y-u.y,s=dx*dx+dy*dy;
        const double q=s?std::clamp(((p.x-u.x)*dx+(p.y-u.y)*dy)/s,0.,1.):0.;
        nearest=std::min(nearest,std::hypot(p.x-u.x-q*dx,p.y-u.y-q*dy));
      });
      const bool inside=filled.fill_rule==core::FillRule::even_odd?winding%2!=0:winding!=0;
      if(!inside||nearest<.3*spacing||std::ranges::any_of(samples,[&](auto q){return std::hypot(q.x-p.x,q.y-p.y)<.4*spacing;}))continue;
      samples.push_back(p);added=true;
      if(samples.size()>kSoftBodyNodeLimit)throw std::runtime_error("Soft Body exceeds mesh refinement budget");
    }
    if(!added)break;
    if(!constrained_delaunay(contours,filled.fill_rule,samples,triangles,stop))
      throw std::runtime_error(stop.stop_requested()?"Soft Body construction cancelled":"Soft Body mesh refinement failed");
  }
  SoftBodyMesh mesh;std::map<std::pair<double,double>,std::size_t> ids;
  const auto index=[&](core::Point p) {
    const auto [it,inserted]=ids.emplace(std::pair{p.x,p.y},mesh.vertices.size());
    if(inserted)mesh.vertices.push_back({p.x+origin.x,p.y+origin.y});
    return it->second;
  };
  std::set<std::array<std::size_t,2>> edges;
  for(const auto& t:triangles) {
    if(orientation(t[0],t[1],t[2])<=extent*extent*1e-8)
      throw std::runtime_error("Soft Body mesh has a thin triangle; simplify the Curve");
    const std::array tri{index(t[0]),index(t[1]),index(t[2])};mesh.triangles.push_back(tri);
    for(int e=0;e<3;++e) {const auto [a,b]=std::minmax(tri[e],tri[(e+1)%3]);edges.insert({a,b});}
  }
  if(mesh.vertices.size()>kSoftBodyNodeLimit||mesh.triangles.size()>kSoftBodyTriangleLimit)
    throw std::runtime_error("Soft Body exceeds the mesh-node budget");
  for(const auto p:boundary) {
    const auto it=ids.find({p.x,p.y});
    if(it==ids.end())throw std::runtime_error("Soft Body triangulation could not retain the boundary");
    mesh.boundary.push_back(it->second);
  }
  mesh.boundary_ends=std::move(boundary_ends);mesh.even_odd=filled.fill_rule==core::FillRule::even_odd;
  mesh.edges.assign(edges.begin(),edges.end());mesh.collision_radius=std::min(tolerance*.25,spacing*.1);
  mesh.collision_radii.resize(mesh.vertices.size());std::size_t begin{};
  for(const auto end:mesh.boundary_ends) {
    for(auto n=begin;n<end;++n) {
      const auto i=mesh.boundary[n],previous=mesh.boundary[n==begin?end-1:n-1],next=mesh.boundary[n+1==end?begin:n+1];
      const auto p=mesh.vertices[i],a=mesh.vertices[previous],b=mesh.vertices[next];
      const double radius=.55*std::min(std::hypot(p.x-a.x,p.y-a.y),std::hypot(p.x-b.x,p.y-b.y));
      mesh.collision_radii[i]=std::min(mesh.collision_radius,radius);
    }
    begin=end;
  }
  return mesh;
}
}
