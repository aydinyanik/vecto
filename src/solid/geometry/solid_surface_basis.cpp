#include "solid/geometry/solid_surface.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/soft_body_mesh.hpp"
#include "geometry/constrained_delaunay.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <stdexcept>

namespace vecto::solid {
namespace {
using Point=core::Point;
using Edge=std::pair<std::uint32_t,std::uint32_t>;
using Clock=std::chrono::steady_clock;
double elapsed(Clock::time_point start) { return std::chrono::duration<double,std::milli>(Clock::now()-start).count(); }
double cross(Point a, Point b, Point c) {return (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);}
double segment_distance_squared(Point p, Point a, Point b) {
  const double dx=b.x-a.x,dy=b.y-a.y;
  const auto t=std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/(dx*dx+dy*dy),0.,1.);
  const auto x=p.x-a.x-t*dx,y=p.y-a.y-t*dy;
  return x*x+y*y;
}
// Normalize fill first: the resulting nested rings use parity equivalently.
bool inside(Point p, const std::vector<geometry::RegionRing>& rings) {
  bool value=false;
  for (const auto& ring:rings) for (std::size_t i=0,j=ring.size()-1;i<ring.size();j=i++) {
    const auto a=ring[i],b=ring[j];
    if ((a.y>p.y)!=(b.y>p.y) && p.x<(b.x-a.x)*(p.y-a.y)/(b.y-a.y)+a.x) value=!value;
  }
  return value;
}
double distance(Point p, const std::vector<geometry::RegionRing>& rings) {
  double result=std::numeric_limits<double>::max();
  for (const auto& ring:rings) for (std::size_t i=0;i<ring.size();++i)
    result=std::min(result,segment_distance_squared(p,ring[i],ring[(i+1)%ring.size()]));
  return std::sqrt(result);
}

void solve_puff(SurfaceBasis& basis) {
  const auto n=basis.points.size();
  std::vector<std::map<std::uint32_t,double>> weights(n);
  std::vector<double> rhs(n),diagonal(n),x(n),residual(n),z(n),direction(n),product(n);
  for (const auto t:basis.triangles) {
    const std::array ids{t.a,t.b,t.c};
    const auto area2=cross(basis.points[t.a],basis.points[t.b],basis.points[t.c]);
    if (!(area2>0)) throw std::runtime_error("Degenerate solid domain triangle");
    for (int j=0;j<3;++j) {
      const auto a=ids[j],b=ids[(j+1)%3],c=ids[(j+2)%3];
      const auto p=basis.points[a],q=basis.points[b],r=basis.points[c];
      const auto w=((p.x-r.x)*(q.x-r.x)+(p.y-r.y)*(q.y-r.y))/(2*area2);
      weights[a][b]+=w; weights[b][a]+=w;
      rhs[a]+=area2/6; // Lumped unit load for -L u = 1, u = 0 on every rim.
    }
  }
  for (std::size_t i=0;i<n;++i) {
    if (basis.boundary[i]) {rhs[i]=0;continue;}
    for (const auto& [j,w]:weights[i]) {(void)j;diagonal[i]+=w;}
    if (!(diagonal[i]>0)) throw std::runtime_error("Invalid solid Poisson diagonal");
    residual[i]=rhs[i]; direction[i]=z[i]=rhs[i]/diagonal[i];
  }
  const auto dot=[](const auto& a,const auto& b) {return std::inner_product(a.begin(),a.end(),b.begin(),0.);};
  auto rz=dot(residual,z);
  const double target=std::max(1e-24,dot(rhs,rhs)*1e-16);
  bool converged=dot(residual,residual)<=target;
  for (unsigned iteration=0;iteration<2000 && !converged;++iteration) {
    std::fill(product.begin(),product.end(),0.);
    for (std::size_t i=0;i<n;++i) if (!basis.boundary[i]) {
      product[i]=diagonal[i]*direction[i];
      for (const auto& [j,w]:weights[i]) if (!basis.boundary[j]) product[i]-=w*direction[j];
    }
    const auto denominator=dot(direction,product);
    if (!(denominator>0)) throw std::runtime_error("Solid Poisson solve lost positive definiteness");
    const auto alpha=rz/denominator;
    for (std::size_t i=0;i<n;++i) {
      x[i]+=alpha*direction[i]; residual[i]-=alpha*product[i];
      z[i]=basis.boundary[i] ? 0 : residual[i]/diagonal[i];
    }
    converged=dot(residual,residual)<=target;
    const auto next=dot(residual,z),beta=next/rz;
    for (std::size_t i=0;i<n;++i) direction[i]=z[i]+beta*direction[i];
    rz=next;
  }
  if (!converged) throw std::runtime_error("Solid Poisson solve did not converge");
  // Independent filled islands each reach the authored height. sqrt(u) gives a
  // vertical rim tangent (an ellipsoidal pillow for a circular source).
  basis.puff.resize(n);
  std::vector<bool> visited(n);
  for (std::uint32_t root=0;root<n;++root) if (!visited[root]) {
    std::vector<std::uint32_t> component{root}; visited[root]=true;
    double maximum=0;
    for (std::size_t at=0;at<component.size();++at) {
      const auto i=component[at]; maximum=std::max(maximum,x[i]);
      for (const auto& [j,w]:weights[i]) { (void)w;
        if (!visited[j]) {visited[j]=true;component.push_back(j);}
      }
    }
    if (!(maximum>0)) throw std::runtime_error("Solid island has no inflated interior");
    for (const auto i:component) {
      if (!basis.boundary[i] && !(x[i]>0)) throw std::runtime_error("Solid Poisson height is not positive");
      basis.puff[i]=std::sqrt(std::max(0.,x[i])/maximum);
    }
  }
}
} // namespace

SurfaceBasis make_surface_basis(const core::CanonicalPath& source, double tolerance) {
  const auto start=Clock::now();
  const auto normalized=core::normalize_canonical_fill(source);
  if (!normalized.path) throw std::runtime_error("Cannot normalize solid source fill");
  auto rings=geometry::flatten_collision_boundaries(*normalized.path,tolerance);
  if (rings.empty()) throw std::runtime_error("Solid source has no filled outline");
  double minx=1e30,miny=1e30,maxx=-1e30,maxy=-1e30;
  for (const auto& ring:rings) for (const auto p:ring) {
    minx=std::min(minx,p.x); miny=std::min(miny,p.y); maxx=std::max(maxx,p.x); maxy=std::max(maxy,p.y);
  }
  const double step=std::max(maxx-minx,maxy-miny)/28;
  if (!(step>0)) throw std::runtime_error("Solid source has zero extent");
  for (auto& ring:rings) {
    geometry::RegionRing refined;
    for (std::size_t i=0;i<ring.size();++i) {
      const auto a=ring[i],b=ring[(i+1)%ring.size()];
      const auto count=std::max(1,int(std::ceil(std::hypot(b.x-a.x,b.y-a.y)/step)));
      for (int j=0;j<count;++j) refined.push_back({a.x+(b.x-a.x)*j/count,a.y+(b.y-a.y)*j/count});
    }
    ring=std::move(refined);
  }
  std::vector<Point> samples;
  const auto add=[&](Point p) {
    if (!inside(p,rings) || distance(p,rings)<step*.025) return;
    if (std::ranges::any_of(samples,[&](Point q) {
      const auto x=p.x-q.x,y=p.y-q.y;return x*x+y*y<(step*.09)*(step*.09);
    })) return;
    if (samples.size()>=3000) throw std::runtime_error("Solid refinement exceeds the lab vertex budget");
    samples.push_back(p);
  };
  // Three close rim bands resolve the vertical tangent, plus an interior lattice.
  for (const auto& ring:rings) for (std::size_t i=0;i<ring.size();++i) {
    const auto a=ring[i],b=ring[(i+1)%ring.size()];
    const auto length=std::hypot(b.x-a.x,b.y-a.y);
    for (const double fraction:{.07,.25,.6}) for (const double sign:{-1.,1.})
      add({(a.x+b.x)*.5-sign*(b.y-a.y)/length*step*fraction,
           (a.y+b.y)*.5+sign*(b.x-a.x)/length*step*fraction});
  }
  for (unsigned row=0;miny+(row+.5)*step<maxy;++row)
    for (double x=minx+(.5+.5*(row%2))*step;x<maxx;x+=step)
      add({x,miny+(row+.5)*step});
  std::vector<geometry::RegionRing> caps;
  const auto sampling_ms=elapsed(start);
  const auto triangulation_start=Clock::now();
  if (!geometry::constrained_delaunay(rings,normalized.path->fill_rule,samples,caps) || caps.empty())
    throw std::runtime_error("Cannot refine the solid filled domain");
  SurfaceBasis basis;
  basis.sampling_ms=sampling_ms;basis.triangulation_ms=elapsed(triangulation_start);
  std::map<std::pair<double,double>,std::uint32_t> ids;
  const auto vertex=[&](Point p) {
    const auto [it,added]=ids.emplace(std::pair{p.x,p.y},std::uint32_t(basis.points.size()));
    if (added) basis.points.push_back({p.x,-p.y});
    return it->second;
  };
  std::map<Edge,std::pair<Edge,unsigned>> edges;
  for (const auto& cap:caps) {
    auto a=vertex(cap[0]),b=vertex(cap[1]),c=vertex(cap[2]);
    if (cross(basis.points[a],basis.points[b],basis.points[c])<0) std::swap(b,c);
    basis.triangles.push_back({a,b,c});
    for (const auto& e:{Edge{a,b},Edge{b,c},Edge{c,a}}) {
      auto& entry=edges[std::minmax(e.first,e.second)]; entry.first=e; ++entry.second;
    }
  }
  basis.boundary.resize(basis.points.size());
  for (const auto& [key,entry]:edges) {
    (void)key;
    if (entry.second==1) {
      const auto [a,b]=entry.first; basis.rim.push_back({a,b}); basis.boundary[a]=basis.boundary[b]=true;
    } else if (entry.second!=2) throw std::runtime_error("Nonmanifold solid domain");
  }
  // Boundary-to-boundary interior chords would pinch a two-sided zero-rim shell.
  // Split them conformingly and give every boundary-only ear a positive interior.
  std::map<Edge,std::uint32_t> splits;
  for (const auto& [e,entry]:edges) if (entry.second==2 && basis.boundary[e.first] && basis.boundary[e.second]) {
    const auto a=basis.points[e.first],b=basis.points[e.second];
    splits[e]=std::uint32_t(basis.points.size()); basis.points.push_back({(a.x+b.x)/2,(a.y+b.y)/2});
  }
  std::vector<Triangle> refined;
  for (const auto t:basis.triangles) {
    const std::array vertices{t.a,t.b,t.c};
    std::vector<std::uint32_t> polygon;
    for (int i=0;i<3;++i) {
      const auto a=vertices[i],b=vertices[(i+1)%3]; polygon.push_back(a);
      if (const auto found=splits.find(std::minmax(a,b));found!=splits.end()) polygon.push_back(found->second);
    }
    if (polygon.size()==3 && !(basis.boundary[t.a] && basis.boundary[t.b] && basis.boundary[t.c])) {
      refined.push_back(t);continue;
    }
    const auto a=basis.points[t.a],b=basis.points[t.b],c=basis.points[t.c];
    const auto center=std::uint32_t(basis.points.size()); basis.points.push_back({(a.x+b.x+c.x)/3,(a.y+b.y+c.y)/3});
    for (std::size_t i=0;i<polygon.size();++i) refined.push_back({polygon[i],polygon[(i+1)%polygon.size()],center});
  }
  basis.triangles=std::move(refined); basis.boundary.resize(basis.points.size());
  if (basis.points.size()>4096) throw std::runtime_error("Solid domain exceeds the lab vertex budget");
  for (std::size_t i=0;i<basis.points.size();++i) {
    const auto p=basis.points[i]; basis.distance.push_back(basis.boundary[i] ? 0 : distance({p.x,-p.y},rings));
  }
  basis.refinement_ms=elapsed(start);
  const auto solve_start=Clock::now(); solve_puff(basis); basis.solve_ms=elapsed(solve_start);
  return basis;
}
} // namespace vecto::solid
