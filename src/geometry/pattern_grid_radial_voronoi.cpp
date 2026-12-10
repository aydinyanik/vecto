#include "pattern_grid_geometry.hpp"
#include "vecto/core/pattern_grid.hpp"

#include <algorithm>
#include <map>
#include <random>
#include <tuple>

namespace vecto::core::pattern_grid_detail {
void radial(Mesh& mesh,const PatternGridIntent& g,double width,double height) {
  const double radius=std::min(width,height)/2;
  const auto point=[&](double u,double v) {
    const double growth=std::abs(g.growth)<1e-8?u:std::expm1(u*g.growth)/std::expm1(g.growth);
    const double r=radius*(g.inner+(1-g.inner)*growth);
    return rotate({r,0},(v*g.sweep+u*g.twist)*pi/180);
  };
  const bool closed=g.output==PatternGridOutput::cells || g.gap_x>0 || g.gap_y>0;
  if(closed) {
    const auto rings=g.radial_lines==RadialGridLines::spokes?1:g.rings;
    const auto spokes=g.radial_lines==RadialGridLines::rings?1:g.spokes;
    const int arc_steps=std::max(4,static_cast<int>(std::ceil(g.sweep/spokes/3)));
    const int radial_steps=std::max(1,static_cast<int>(std::ceil(std::abs(g.twist)/rings/3)));
    for(std::uint32_t ring=0;ring<rings;++ring)for(std::uint32_t spoke=0;spoke<spokes;++spoke) {
      Polygon cell;
      for(int k=0;k<=arc_steps;++k)cell.push_back(point(double(ring)/rings,(spoke+double(k)/arc_steps)/spokes));
      for(int k=1;k<=radial_steps;++k)cell.push_back(point((ring+double(k)/radial_steps)/rings,double(spoke+1)/spokes));
      for(int k=arc_steps-1;k>=0;--k)cell.push_back(point(double(ring+1)/rings,(spoke+double(k)/arc_steps)/spokes));
      for(int k=radial_steps-1;k>0;--k)cell.push_back(point((ring+double(k)/radial_steps)/rings,double(spoke)/spokes));
      mesh.add(std::move(cell),ring+spoke,ring==0&&g.inner==0?0:1,
          ((spoke+.5)/spokes*g.sweep+(ring+.5)/rings*g.twist)*pi/180);
    }
    return;
  }
  if(g.radial_lines!=RadialGridLines::spokes) {
    const int steps=std::max(24,static_cast<int>(std::ceil(g.sweep/2)));
    for(std::uint32_t ring=g.inner>0?0:1;ring<=g.rings;++ring) {
      Polygon line;for(int k=0;k<=steps;++k)line.push_back(point(double(ring)/g.rings,double(k)/steps));
      mesh.lines.push_back(std::move(line));
    }
  }
  if(g.radial_lines!=RadialGridLines::rings) {
    const std::uint32_t ends=g.sweep<360?g.spokes+1:g.spokes;
    const int steps=std::max(1,static_cast<int>(std::ceil(std::abs(g.twist)/3)));
    for(std::uint32_t spoke=0;spoke<ends;++spoke) {
      Polygon line;for(int k=0;k<=steps;++k)line.push_back(point(double(k)/steps,double(spoke)/g.spokes));
      mesh.lines.push_back(std::move(line));
    }
  }
}

void voronoi(Mesh& mesh,const PatternGridIntent& g,double width,double height) {
  std::mt19937 random(g.seed);
  const auto unit=[&] {return double(random())/4294967296.0;};
  const int columns=static_cast<int>(std::clamp(std::ceil(std::sqrt(g.sites*width/height)),1.0,double(g.sites)));
  const int rows=static_cast<int>((g.sites+columns-1)/columns);
  std::vector<Point> sites;sites.reserve(g.sites);
  for(std::uint32_t i=0;i<g.sites;++i) {
    const Point ordered{((i%columns+.5)/columns-.5)*width,((i/columns+.5)/rows-.5)*height};
    const Point scattered{(unit()-.5)*width,(unit()-.5)*height};
    sites.push_back(lerp(ordered,scattered,g.distribution));
  }
  for(std::uint32_t iteration=0;iteration<=g.relaxation;++iteration) {
    std::vector<Point> next;next.reserve(sites.size());
    for(std::size_t i=0;i<sites.size();++i) {
      auto polygon=rectangle(-width/2,-height/2,width,height);
      for(std::size_t j=0;j<sites.size()&&!polygon.empty();++j) {
        if(i==j)continue;
        const auto n=sub(sites[j],sites[i]);
        const auto middle=midpoint(sites[j],sites[i]);
        polygon=half_plane(polygon,n,n.x*middle.x+n.y*middle.y);
      }
      // Area centroid, rather than vertex average, implements Lloyd relaxation.
      double area=0;Point centroid{};
      for(std::size_t k=0;k<polygon.size();++k) {
        const auto a=polygon[k],b=polygon[(k+1)%polygon.size()];
        const double cross=a.x*b.y-b.x*a.y;area+=cross;
        centroid=add(centroid,mul(add(a,b),cross));
      }
      next.push_back(std::abs(area)>1e-12?mul(centroid,1/(3*area)):sites[i]);
      if(iteration==g.relaxation) {
        const auto type=static_cast<std::uint32_t>(polygon.size()>3?polygon.size()-3:0);
        mesh.add(std::move(polygon),static_cast<std::int64_t>(i%columns+2*(i/columns)),type);
      }
    }
    sites=std::move(next);
  }
}

void penrose(Mesh& mesh,const PatternGridIntent& g) {
  // Robinson triangle inflation with matching orientations. Joining triangles
  // across their equal-type base produces the thick and thin Penrose rhombi.
  struct Triangle { bool thin;Point a,b,c; };
  constexpr double phi=1.6180339887498948482;
  const double radius=std::pow(phi,static_cast<int>(g.depth)+1);
  std::vector<Triangle> triangles;
  for(int i=0;i<10;++i) {
    auto b=rotate({radius,0},(2*i-1)*pi/10),c=rotate({radius,0},(2*i+1)*pi/10);
    if(i%2==0)std::swap(b,c);
    triangles.push_back({true,{},b,c});
  }
  for(std::uint32_t depth=0;depth<g.depth;++depth) {
    std::vector<Triangle> next;
    for(const auto& t:triangles) {
      if(t.thin) {
        const auto p=lerp(t.a,t.b,1/phi);
        next.push_back({true,t.c,p,t.b});next.push_back({false,p,t.c,t.a});
      }else {
        const auto q=lerp(t.b,t.a,1/phi),r=lerp(t.b,t.c,1/phi);
        next.push_back({false,r,t.c,t.a});next.push_back({false,q,r,t.b});next.push_back({true,r,q,t.a});
      }
    }triangles=std::move(next);
  }
  using Key=std::array<std::int64_t,4>;
  std::map<Key,Triangle> pending;
  const auto emit=[&](const Triangle& t,Polygon polygon) {
    const auto axis=sub(t.a,midpoint(t.b,t.c));
    const double angle=std::atan2(axis.y,axis.x);
    const auto direction=static_cast<std::int64_t>(std::llround(angle*5/pi));
    const auto type=t.thin?0u:1u;
    mesh.add(std::move(polygon),(direction%5+5)%5+2*type,type,angle);
  };
  for(const auto& t:triangles) {
    auto b=t.b,c=t.c;
    if(std::tie(b.x,b.y)>std::tie(c.x,c.y))std::swap(b,c);
    const Key key{std::llround(b.x*1e7),std::llround(b.y*1e7),std::llround(c.x*1e7),std::llround(c.y*1e7)};
    const auto found=pending.find(key);
    if(found==pending.end())pending.emplace(key,t);
    else {emit(t,{t.a,t.b,found->second.a,t.c});pending.erase(found);}
  }
  for(const auto& [key,t]:pending) {(void)key;emit(t,{t.a,t.b,t.c});}
}
} // namespace vecto::core::pattern_grid_detail
