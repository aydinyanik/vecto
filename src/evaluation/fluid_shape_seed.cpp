#include "fluid_shape_seed.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <unordered_map>

namespace vecto::core {
namespace {
Point sub(Point a,Point b){return {a.x-b.x,a.y-b.y};}
Point add(Point a,Point b){return {a.x+b.x,a.y+b.y};}
Point mul(Point a,double s){return {a.x*s,a.y*s};}
double dot(Point a,Point b){return a.x*b.x+a.y*b.y;}
double cross(Point a,Point b){return a.x*b.y-a.y*b.x;}
using Polygon=std::vector<Point>;

std::uint64_t mix(std::uint64_t value) {
  value=(value^(value>>30))*0xBF58476D1CE4E5B9ULL;value=(value^(value>>27))*0x94D049BB133111EBULL;
  return value^(value>>31);
}
// Deterministic jitter, independent of the activation, keeps shards stable.
Point site(const FluidSeedLattice& lattice,int x,int y) {
  constexpr double jitter=.42;
  const auto h=mix((std::uint64_t(std::uint32_t(x))<<32)|std::uint32_t(y));
  const double u=double(h&0xffffffffULL)/4294967295.,v=double(h>>32)/4294967295.;
  return {(x+.5+jitter*(2*u-1))*lattice.spacing,(y+.5+jitter*(2*v-1))*lattice.spacing};
}
// Keeps the part of `subject` with dot(p - origin, normal) <= 0. Concave
// subjects may keep zero-width bridges along the clip line, which neither
// change their signed area nor their nonzero coverage.
Polygon clip(const Polygon& subject,Point origin,Point normal) {
  Polygon out;if(subject.empty())return out;
  out.reserve(subject.size()+4);
  for(std::size_t i=0;i<subject.size();++i) {
    const auto a=subject[i],b=subject[(i+1)%subject.size()];
    const double da=dot(sub(a,origin),normal),db=dot(sub(b,origin),normal);
    if(da<=0)out.push_back(a);
    if((da<0&&db>0)||(da>0&&db<0))out.push_back(add(a,mul(sub(b,a),da/(da-db))));
  }
  return out;
}
double signed_area(const Polygon& p) {
  double sum{};for(std::size_t i=0;i<p.size();++i)sum+=cross(p[i],p[(i+1)%p.size()]);return sum*.5;
}
Point area_moment(const Polygon& p) {
  Point sum{};
  for(std::size_t i=0;i<p.size();++i) {
    const auto a=p[i],b=p[(i+1)%p.size()];const double c=cross(a,b);
    sum=add(sum,mul(add(a,b),c/6));
  }
  return sum;
}
// Drops repeated and collinear vertices left by clipping, keeping corners exact.
void tidy(Polygon& p,double epsilon) {
  bool changed=true;
  while(changed&&p.size()>=3) {
    changed=false;
    for(std::size_t i=0;i<p.size()&&p.size()>=3;) {
      const auto a=p[(i+p.size()-1)%p.size()],b=p[i],c=p[(i+1)%p.size()];
      const auto ab=sub(b,a),bc=sub(c,b);
      const bool collinear=std::abs(cross(ab,bc))<=epsilon*std::max(std::hypot(bc.x,bc.y),epsilon)&&dot(ab,bc)>=0;
      if(std::hypot(ab.x,ab.y)<=epsilon||collinear) {
        p.erase(p.begin()+std::ptrdiff_t(i));changed=true;
      } else ++i;
    }
  }
  if(p.size()<3)p.clear();
}
// Ensures a round grain can grow out of the shard: no edge spans more than
// a third of a site, so every contour keeps enough vertices to bend.
void densify(Polygon& p,double limit) {
  Polygon out;out.reserve(p.size()*2);
  for(std::size_t i=0;i<p.size();++i) {
    const auto a=p[i],b=p[(i+1)%p.size()];out.push_back(a);
    const int pieces=int(std::ceil(std::hypot(b.x-a.x,b.y-a.y)/limit));
    for(int k=1;k<pieces;++k)out.push_back(add(a,mul(sub(b,a),double(k)/pieces)));
  }
  p=std::move(out);
}
struct Edge { Point a,b; };
} // namespace

std::vector<std::vector<Point>> flatten_fluid_contours(const CanonicalPath& path,const AffineTransform& m,
    double tolerance,bool outline) {
  std::vector<std::vector<Point>> result;std::vector<Point> current;
  const auto apply=[&](Point p){return Point{m.a*p.x+m.c*p.y+m.tx,m.b*p.x+m.d*p.y+m.ty};};
  Point cursor{},start{};
  const auto push=[&](Point p){if(current.empty()||current.back()!=p)current.push_back(p);};
  const auto flush=[&](bool closed) {
    if(outline&&closed&&!current.empty()&&current.front()!=current.back())current.push_back(current.front());
    if(current.size()>=(outline?2u:3u))result.push_back(std::move(current));
    current.clear();
  };
  const auto pieces = [&](double deviation) {
    const double count = std::ceil(std::sqrt(.75 * deviation / tolerance));
    if (!std::isfinite(count)) return 256;
    return static_cast<int>(std::clamp(count, 1.0, 256.0));
  };
  for(const auto& e:path.elements) {
    if(e.verb==PathVerb::move){flush(false);cursor=start=apply(e.points[0]);push(cursor);continue;}
    if(e.verb==PathVerb::close){flush(true);cursor=start;continue;}
    if(current.empty())push(cursor);
    if(e.verb==PathVerb::line){cursor=apply(e.points[0]);push(cursor);continue;}
    if(e.verb==PathVerb::quadratic) {
      const auto c=apply(e.points[0]),d=apply(e.points[1]);
      const auto dd=add(sub(cursor,mul(c,2)),d);const int n=pieces(std::hypot(dd.x,dd.y));
      for(int k=1;k<=n;++k){const double t=double(k)/n,s=1-t;
        push({s*s*cursor.x+2*s*t*c.x+t*t*d.x,s*s*cursor.y+2*s*t*c.y+t*t*d.y});}
      cursor=d;continue;
    }
    const auto b=apply(e.points[0]),c=apply(e.points[1]),d=apply(e.points[2]);
    const auto d1=add(sub(cursor,mul(b,2)),c),d2=add(sub(b,mul(c,2)),d);
    const int n=pieces(std::max(std::hypot(d1.x,d1.y),std::hypot(d2.x,d2.y)));
    for(int k=1;k<=n;++k) {
      const double t=double(k)/n,s=1-t;
      push({s*s*s*cursor.x+3*s*s*t*b.x+3*s*t*t*c.x+t*t*t*d.x,s*s*s*cursor.y+3*s*s*t*b.y+3*s*t*t*c.y+t*t*t*d.y});
    }
    cursor=d;
  }
  flush(false);
  if(!outline)for(auto& contour:result)if(contour.size()>3&&contour.front()==contour.back())contour.pop_back();
  return result;
}

void seed_fluid_shapes(std::span<const FluidShapeSource> sources,const FluidSeedLattice& lattice,
    std::vector<unsigned char>& occupied,std::vector<PhysicsFluidParticle>& particles,
    PhysicsFluidShards& shards,std::stop_token stop) {
  const double s=lattice.spacing,epsilon=s*1e-7;
  const double width=lattice.columns*s,height=lattice.rows*s,margin=s*1e-4;
  if(sources.size()>=4095)throw std::runtime_error("FLIP: too many shape sources in one domain");
  const auto cell_polygon=[&](int x,int y) {
    const auto c=site(lattice,x,y);
    Polygon p{{c.x-2*s,c.y-2*s},{c.x+2*s,c.y-2*s},{c.x+2*s,c.y+2*s},{c.x-2*s,c.y+2*s}};
    for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx) {
      if(!dx&&!dy)continue;
      const int nx=x+dx,ny=y+dy;if(nx<0||ny<0||nx>=lattice.columns||ny>=lattice.rows)continue;
      const auto n=site(lattice,nx,ny);p=clip(p,mul(add(c,n),.5),sub(n,c));
    }
    // Particles must start strictly inside the tank.
    p=clip(p,{margin,0},{-1,0});p=clip(p,{width-margin,0},{1,0});
    p=clip(p,{0,margin},{0,-1});p=clip(p,{0,height-margin},{0,1});
    return p;
  };
  const auto coordinate = [&](double value, int limit) {
    const double cell = std::floor(value / s);
    if (std::isnan(cell)) throw std::runtime_error("FLIP: invalid shape coordinate");
    return static_cast<int>(std::clamp(cell, -3.0, double(limit) + 3.0));
  };
  const auto owner=[&](Point p) {
    const int x = coordinate(p.x, lattice.columns);
    const int y = coordinate(p.y, lattice.rows);
    int best = -1;
    double distance = 1e300;
    for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx) {
      const int nx=x+dx,ny=y+dy;if(nx<0||ny<0||nx>=lattice.columns||ny>=lattice.rows)continue;
      const auto c=site(lattice,nx,ny);const double d=dot(sub(p,c),sub(p,c));
      if(d<distance){distance=d;best=ny*lattice.columns+nx;}
    }
    return best;
  };
  std::size_t work{};
  for(std::uint32_t index=0;index<sources.size();++index) {
    if(sources[index].fill.empty())continue;
    // Shards are positive outside and negative in holes, whichever way the
    // source's y-flipped contours wind.
    auto fill=sources[index].fill;double total{};
    for(const auto& contour:fill)total+=signed_area(contour);
    if(total<0)for(auto& contour:fill)std::ranges::reverse(contour);
    const FluidShapeSource source{sources[index].id,std::move(fill),sources[index].outline};
    const auto source_slot=std::uint32_t(shards.sources.size());shards.sources.push_back(source.id);
    // Fill edges, binned per lattice row band (by seed y) and per site box.
    std::vector<Edge> edges;Point low{1e300,1e300},high{-1e300,-1e300};
    for(const auto& contour:source.fill)for(std::size_t i=0;i<contour.size();++i) {
      edges.push_back({contour[i],contour[(i+1)%contour.size()]});
      low={std::min(low.x,contour[i].x),std::min(low.y,contour[i].y)};high={std::max(high.x,contour[i].x),std::max(high.y,contour[i].y)};
    }
    const int x0 = std::max(0, coordinate(low.x, lattice.columns) - 2);
    const int y0 = std::max(0, coordinate(low.y, lattice.rows) - 2);
    const int x1 = std::min(lattice.columns - 1, coordinate(high.x, lattice.columns) + 2);
    const int y1 = std::min(lattice.rows - 1, coordinate(high.y, lattice.rows) + 2);
    if(x0>x1||y0>y1)continue;
    const int bins_x=x1-x0+1,bins_y=y1-y0+1;
    std::vector<std::vector<std::uint32_t>> boxes(std::size_t(bins_x)*bins_y),bands(static_cast<std::size_t>(bins_y));
    for(std::uint32_t e=0;e<edges.size();++e) {
      const auto& edge=edges[e];
      const int ex0 = std::clamp(coordinate(std::min(edge.a.x, edge.b.x), lattice.columns) - x0 - 2, 0, bins_x - 1);
      const int ex1 = std::clamp(coordinate(std::max(edge.a.x, edge.b.x), lattice.columns) - x0 + 2, 0, bins_x - 1);
      const int ey0 = std::clamp(coordinate(std::min(edge.a.y, edge.b.y), lattice.rows) - y0 - 2, 0, bins_y - 1);
      const int ey1 = std::clamp(coordinate(std::max(edge.a.y, edge.b.y), lattice.rows) - y0 + 2, 0, bins_y - 1);
      work+=std::size_t(ex1-ex0+1)*(ey1-ey0+1);
      if(work>64*1024*1024)throw std::runtime_error("FLIP: shape seeding exceeds its work budget; simplify the shape or increase Cell Size");
      for(int y=ey0;y<=ey1;++y) {
        bands[std::size_t(y)].push_back(e);
        for(int x=ex0;x<=ex1;++x)boxes[std::size_t(y)*bins_x+x].push_back(e);
      }
    }
    const auto winding=[&](Point p,int band) {
      int w{};
      for(const auto e:bands[std::size_t(band)]) {
        const auto& edge=edges[e];
        if(edge.a.y<=p.y){if(edge.b.y>p.y&&cross(sub(edge.b,edge.a),sub(p,edge.a))>0)++w;}
        else if(edge.b.y<=p.y&&cross(sub(edge.b,edge.a),sub(p,edge.a))<0)--w;
      }
      return w;
    };
    std::unordered_map<int,std::size_t> shard_of; // lattice site -> shard index
    std::vector<std::vector<Polygon>> contours;std::vector<std::vector<Polygon>> outlines;
    // Too small to simulate on their own; they join a neighbor so the shards
    // still tile the fill exactly.
    struct Sliver { int site{}; double area{}; Point center{}; std::vector<Polygon> pieces; };
    std::vector<Sliver> slivers;
    for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x) {
      if(stop.stop_requested())return;
      auto cell=cell_polygon(x,y);if(cell.size()<3)continue;
      const auto& near=boxes[std::size_t(y-y0)*bins_x+(x-x0)];
      std::vector<Polygon> pieces;
      Point lo=cell.front(),hi=lo;for(const auto p:cell){lo={std::min(lo.x,p.x),std::min(lo.y,p.y)};hi={std::max(hi.x,p.x),std::max(hi.y,p.y)};}
      const bool crossed=std::ranges::any_of(near,[&](const auto e) {
        const auto& edge=edges[e];
        return std::max(edge.a.x,edge.b.x)>=lo.x&&std::min(edge.a.x,edge.b.x)<=hi.x&&
            std::max(edge.a.y,edge.b.y)>=lo.y&&std::min(edge.a.y,edge.b.y)<=hi.y;
      });
      if(!crossed) {
        if(winding(site(lattice,x,y),y-y0)==0)continue;
        pieces.push_back(std::move(cell));
      } else for(const auto& contour:source.fill) {
        auto piece=contour;
        work+=contour.size()*cell.size();
        if(work>64*1024*1024)throw std::runtime_error("FLIP: shape seeding exceeds its work budget; simplify the shape or increase Cell Size");
        for(std::size_t i=0;i<cell.size()&&!piece.empty();++i) {
          const auto a=cell[i],b=cell[(i+1)%cell.size()];
          piece=clip(piece,a,Point{b.y-a.y,a.x-b.x}); // outward normal of a CCW edge
        }
        tidy(piece,epsilon);
        if(!piece.empty())pieces.push_back(std::move(piece));
      }
      double area{};Point moment{};
      for(const auto& piece:pieces){area+=signed_area(piece);moment=add(moment,area_moment(piece));}
      if(area<=s*s*1e-4) {
        if(area>0)slivers.push_back({y*lattice.columns+x,area,mul(moment,1/area),std::move(pieces)});
        continue;
      }
      const auto center=mul(moment,1/area);
      for(auto& piece:pieces) {
        if(signed_area(piece)>0)densify(piece,s*.35);
        for(auto& p:piece)p=sub(p,center);
      }
      const int lattice_index=y*lattice.columns+x;occupied[std::size_t(lattice_index)]=1;
      if(particles.size()>=kFluidMaxParticles)throw std::runtime_error("FLIP: shape sources exceed 65536 particles; increase Cell Size");
      const auto id=((lattice.interval<<12)|(source_slot+1))*kFluidMaxParticles+std::uint64_t(lattice_index)+1;
      particles.push_back({center,lattice.velocity,area,id,0});
      shard_of.emplace(lattice_index,contours.size());
      contours.push_back(std::move(pieces));outlines.emplace_back();
      shards.shards.push_back({id,source_slot,0,0,0,0});
    }
    const auto first_particle=particles.size()-contours.size();
    for(auto& sliver:slivers) {
      const int sx=sliver.site%lattice.columns,sy=sliver.site/lattice.columns;
      std::optional<std::size_t> nearest;double distance=1e300;
      for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx)
        if(const auto found=shard_of.find((sy+dy)*lattice.columns+sx+dx);found!=shard_of.end()) {
          const auto d=sub(particles[first_particle+found->second].position,sliver.center);
          if(dot(d,d)<distance){distance=dot(d,d);nearest=found->second;}
        }
      if(!nearest)continue;
      auto& particle=particles[first_particle+*nearest];
      for(auto& piece:sliver.pieces){for(auto& p:piece)p=sub(p,particle.position);contours[*nearest].push_back(std::move(piece));}
      particle.area+=sliver.area;shard_of.emplace(sliver.site,*nearest);
    }
    // Outline pieces follow the shard that owns them: split exactly where the
    // stroke crosses a Voronoi boundary, at the bisector of the two sites.
    const auto first_shard=shards.shards.size()-contours.size();
    for(const auto& line:source.outline) {
      int current=-1;Polygon piece;
      const auto close_piece=[&] {
        if(current>=0&&piece.size()>=2)if(const auto found=shard_of.find(current);found!=shard_of.end()) {
          const auto& c=particles[particles.size()-contours.size()+found->second].position;
          for(auto& p:piece)p=sub(p,c);
          outlines[found->second].push_back(std::move(piece));
        }
        piece.clear();
      };
      for(std::size_t i=0;i+1<line.size();++i) {
        const auto a=line[i],b=line[i+1];const auto d=sub(b,a);
        const double requested_steps = std::max(1.0, std::ceil(std::hypot(d.x, d.y) / (s * .25)));
        constexpr std::size_t work_budget = 64U * 1024U * 1024U;
        if (!std::isfinite(requested_steps) || requested_steps > double(work_budget - work)) {
          throw std::runtime_error("FLIP: shape seeding exceeds its work budget; simplify the shape or increase Cell Size");
        }
        work += static_cast<std::size_t>(requested_steps);
        const int steps = static_cast<int>(requested_steps);
        double t0=0;int o0=owner(a);
        if(current!=o0){close_piece();current=o0;piece.push_back(a);}
        for(int k=1;k<=steps;++k) {
          const double t1=double(k)/steps;const int o1=owner(add(a,mul(d,t1)));
          if(o1!=o0&&o0>=0&&o1>=0) {
            const auto s0=site(lattice,o0%lattice.columns,o0/lattice.columns),s1=site(lattice,o1%lattice.columns,o1/lattice.columns);
            // |p - s0|^2 = |p - s1|^2 is linear in t along the segment.
            const auto n=sub(s1,s0);const double denominator=2*dot(d,n);
            double t=denominator!=0?(dot(add(s1,s0),n)-2*dot(a,n))/denominator:(t0+t1)*.5;
            t=std::clamp(t,t0,t1);
            const auto split=add(a,mul(d,t));
            piece.push_back(split);close_piece();current=o1;piece.push_back(split);
          }
          t0=t1;o0=o1;
        }
        piece.push_back(b);
      }
      close_piece();
    }
    for(std::size_t i=0;i<contours.size();++i) {
      auto& shard=shards.shards[first_shard+i];
      shard.first_contour=std::uint32_t(shards.contour_ends.size());
      for(const auto& piece:contours[i]) {
        shards.contour_points.insert(shards.contour_points.end(),piece.begin(),piece.end());
        shards.contour_ends.push_back(std::uint32_t(shards.contour_points.size()));
      }
      shard.contour_end=std::uint32_t(shards.contour_ends.size());
      shard.first_outline=std::uint32_t(shards.outline_ends.size());
      for(const auto& piece:outlines[i]) {
        shards.outline_points.insert(shards.outline_points.end(),piece.begin(),piece.end());
        shards.outline_ends.push_back(std::uint32_t(shards.outline_points.size()));
      }
      shard.outline_end=std::uint32_t(shards.outline_ends.size());
    }
  }
}
} // namespace vecto::core
