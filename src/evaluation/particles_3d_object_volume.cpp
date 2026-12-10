#include "particles_3d_object_volume.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
using Vec=std::array<double,3>;
constexpr double kTargetCells=double(1U<<18), kAxisCells=512;
constexpr std::uint32_t kNone=UINT32_MAX;
// Triangle-by-column (or cell) visits a voxelisation may make before it gives up.
constexpr std::size_t kVisitLimit=std::size_t(1)<<26;
constexpr std::size_t kSectionWords=8;

Vec sub(const Vec& a,const Vec& b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
Vec cross(const Vec& a,const Vec& b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
double dot(const Vec& a,const Vec& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
std::uint32_t word(double value){return std::bit_cast<std::uint32_t>(float(value));}

// A sample lattice: the first sample, the spacing and the samples per axis (X fastest).
struct Lattice final {
  Vec origin{};
  double step{};
  std::array<std::uint32_t,3> size{};
  [[nodiscard]] std::size_t count() const {return std::size_t(size[0])*size[1]*size[2];}
};

void check(std::size_t words,std::size_t maximum_bytes) {
  if(words>UINT32_MAX || words*sizeof(std::uint32_t)>maximum_bytes)
    throw std::runtime_error("3D particle Object Volume needs "+std::to_string(words*sizeof(std::uint32_t))+
        " bytes of birth table; the simulation input limit leaves "+std::to_string(maximum_bytes)+".");
}
void visits(std::size_t count) {
  if(count>kVisitLimit)throw std::runtime_error("3D particle Object Volume source is too detailed to fill; use Random Fast or a larger Grid Spacing.");
}

// Edge function of (y, z) against u->v in the YZ projection; swapping u and v negates it exactly.
double edge(const Vec& u,const Vec& v,double y,double z) {
  const bool swap=u[1]>v[1] || (u[1]==v[1] && u[2]>v[2]);
  const Vec& a=swap?v:u;const Vec& b=swap?u:v;
  const double value=(b[1]-a[1])*(z-a[2])-(b[2]-a[2])*(y-a[1]);
  return swap?-value:value;
}
// Where the +X ray through (y, z) crosses triangle abc, if it does. A point on an edge counts
// for exactly one of two triangles that share the edge facing the same way (a top-left rule),
// so a ray through a shared edge or vertex crosses the surface once.
std::optional<double> crossing(const Vec& a,const Vec& b,const Vec& c,double y,double z) {
  const double area=edge(a,b,c[1],c[2]);
  if(area==0 || !std::isfinite(area))return std::nullopt;
  const double sign=area>0?1:-1;
  const std::array<const Vec*,3> corner{&a,&b,&c};
  std::array<double,3> weight{};
  for(unsigned i=0;i<3;++i) {
    const Vec& u=*corner[(i+1)%3];const Vec& v=*corner[(i+2)%3];
    const double value=sign*edge(u,v,y,z);
    if(value<0)return std::nullopt;
    if(value==0) {
      const double dy=sign*(v[1]-u[1]),dz=sign*(v[2]-u[2]);
      if(!(dz<0 || (dz==0 && dy>0)))return std::nullopt;
    }
    weight[i]=value;
  }
  const double total=weight[0]+weight[1]+weight[2];
  if(!(total>0))return std::nullopt;
  return (weight[0]*a[0]+weight[1]*b[0]+weight[2]*c[0])/total;
}
// The lattice indices [first, last] along `axis` whose samples lie in [low, high].
std::pair<std::int64_t,std::int64_t> indices(const Lattice& lattice,unsigned axis,double low,double high) {
  const double count=double(lattice.size[axis]);
  const double from=std::clamp(std::ceil((low-lattice.origin[axis])/lattice.step),0.,count);
  const double to=std::clamp(std::floor((high-lattice.origin[axis])/lattice.step),-1.,count-1);
  return {std::int64_t(from),std::int64_t(to)};
}
// Calls `inside(sample, group)` for each lattice sample and each group whose surface the +X
// ray crosses an odd number of times before the sample, in increasing sample order. A group
// crossed an odd number of times along a whole ray is open there and encloses nothing on it.
template<class Inside> void classify(const Particle3DVolumeMesh& mesh,const Lattice& lattice,std::uint32_t groups,Inside&& inside) {
  const std::size_t nx=lattice.size[0],ny=lattice.size[1],columns=ny*lattice.size[2];
  struct Cover final { std::int64_t j0{}, j1{-1}, k0{}, k1{-1}; };
  std::vector<Cover> covers(mesh.triangles.size());
  std::size_t total{};
  for(std::size_t t=0;t<mesh.triangles.size();++t) {
    const auto& tri=mesh.triangles[t];
    const auto& a=mesh.positions[tri[0]];const auto& b=mesh.positions[tri[1]];const auto& c=mesh.positions[tri[2]];
    const auto [j0,j1]=indices(lattice,1,std::min({a[1],b[1],c[1]}),std::max({a[1],b[1],c[1]}));
    const auto [k0,k1]=indices(lattice,2,std::min({a[2],b[2],c[2]}),std::max({a[2],b[2],c[2]}));
    if(j0>j1 || k0>k1)continue;
    covers[t]={j0,j1,k0,k1};total+=std::size_t(j1-j0+1)*std::size_t(k1-k0+1);visits(total);
  }
  std::vector<std::uint32_t> start(columns+1,0),bins(total);
  for(const auto& cover:covers)for(auto k=cover.k0;k<=cover.k1;++k)for(auto j=cover.j0;j<=cover.j1;++j)++start[std::size_t(j)+ny*std::size_t(k)+1];
  for(std::size_t i=0;i<columns;++i)start[i+1]+=start[i];
  {
    auto fill=start;
    for(std::size_t t=0;t<covers.size();++t)for(auto k=covers[t].k0;k<=covers[t].k1;++k)for(auto j=covers[t].j0;j<=covers[t].j1;++j)
      bins[fill[std::size_t(j)+ny*std::size_t(k)]++]=std::uint32_t(t);
  }
  struct Hit final { double x; std::uint32_t group; };
  std::vector<Hit> hits;std::vector<std::uint32_t> parity(groups,0),counts(groups,0),odd,touched;
  for(std::size_t column=0;column<columns;++column) {
    if(start[column]==start[column+1])continue;
    const double y=lattice.origin[1]+double(column%ny)*lattice.step,z=lattice.origin[2]+double(column/ny)*lattice.step;
    hits.clear();
    for(auto b=start[column];b<start[column+1];++b) {
      const auto t=bins[b];const auto& tri=mesh.triangles[t];
      if(const auto x=crossing(mesh.positions[tri[0]],mesh.positions[tri[1]],mesh.positions[tri[2]],y,z))hits.push_back({*x,mesh.groups[t]});
    }
    if(hits.empty())continue;
    touched.clear();
    for(const auto& hit:hits)if(counts[hit.group]++==0)touched.push_back(hit.group);
    std::erase_if(hits,[&](const Hit& hit){return counts[hit.group]%2!=0;});
    for(const auto g:touched)counts[g]=0;
    std::ranges::sort(hits,{},&Hit::x);
    odd.clear();std::size_t next{};
    for(std::size_t i=0;i<nx;++i) {
      const double x=lattice.origin[0]+double(i)*lattice.step;
      for(;next<hits.size() && hits[next].x<x;++next) {
        const auto g=hits[next].group;
        if((parity[g]^=1U)!=0)odd.push_back(g);else std::erase(odd,g);
      }
      for(const auto g:odd)inside(i+nx*column,g);
    }
    for(const auto g:odd)parity[g]=0;
  }
}
// Whether triangle abc touches the cube of half size `half` around `centre` (separating axes).
bool overlaps(const Vec& centre,double half,const Vec& a,const Vec& b,const Vec& c) {
  const Vec v0=sub(a,centre),v1=sub(b,centre),v2=sub(c,centre);
  const auto separated=[&](const Vec& n) {
    const double p0=dot(n,v0),p1=dot(n,v1),p2=dot(n,v2),r=half*(std::abs(n[0])+std::abs(n[1])+std::abs(n[2]));
    return std::min({p0,p1,p2})>r || std::max({p0,p1,p2})<-r;
  };
  for(unsigned i=0;i<3;++i)if(std::min({v0[i],v1[i],v2[i]})>half || std::max({v0[i],v1[i],v2[i]})<-half)return false;
  const std::array<Vec,3> edges{sub(v1,v0),sub(v2,v1),sub(v0,v2)};
  if(separated(cross(edges[0],edges[1])))return false;
  for(const auto& e:edges)for(unsigned i=0;i<3;++i) {
    Vec unit{};unit[i]=1;
    if(separated(cross(unit,e)))return false;
  }
  return true;
}
} // namespace

std::optional<Particle3DVolumeWords> particle_3d_volume_words(const Particle3DVolumeMesh& mesh,
    const Particle3DObjectVolume& volume,std::size_t maximum_bytes) {
  if(mesh.parts.size()!=mesh.positions.size() || mesh.groups.size()!=mesh.triangles.size())
    throw std::runtime_error("3D particle Object Volume mesh is malformed.");
  // The vertices the triangles use, their closed surface and the bounds.
  std::vector<std::uint32_t> vertex_group(mesh.positions.size(),kNone);
  Vec low{INFINITY,INFINITY,INFINITY},high{-INFINITY,-INFINITY,-INFINITY};
  std::uint32_t groups{};
  for(std::size_t t=0;t<mesh.triangles.size();++t) {
    groups=std::max(groups,mesh.groups[t]+1);
    for(const auto v:mesh.triangles[t]) {
      if(v>=mesh.positions.size())throw std::runtime_error("3D particle Object Volume mesh is malformed.");
      if(vertex_group[v]==kNone)vertex_group[v]=mesh.groups[t];
      for(unsigned c=0;c<3;++c){low[c]=std::min(low[c],mesh.positions[v][c]);high[c]=std::max(high[c],mesh.positions[v][c]);}
    }
  }
  const Vec extent=sub(high,low);
  const double longest=std::max({extent[0],extent[1],extent[2]});
  if(mesh.triangles.empty() || !(longest>0) || !std::isfinite(longest) || !(std::min({extent[0],extent[1],extent[2]})>0))return std::nullopt;
  // Cubic cells, about kTargetCells across the bounds and at most kAxisCells along an axis.
  Lattice cells;cells.step=std::max(std::cbrt(extent[0]*extent[1]*extent[2]/kTargetCells),longest/kAxisCells);
  for(unsigned c=0;c<3;++c) {
    cells.size[c]=std::uint32_t(std::clamp(std::ceil(extent[c]/cells.step),1.,kAxisCells+1));
    cells.origin[c]=low[c]+.5*cells.step;
  }
  const double h=cells.step;
  const std::size_t nx=cells.size[0],ny=cells.size[1],count=cells.count();
  const bool exact=volume.fill==Particle3DObjectFill::random_exact;
  // Which surfaces enclose each cell centre: the first, and (Random Exact) all of them.
  std::vector<std::uint32_t> first(count,kNone);
  std::vector<std::pair<std::uint32_t,std::uint32_t>> enclosing;
  classify(mesh,cells,groups,[&](std::size_t cell,std::uint32_t group) {
    if(first[cell]==kNone)first[cell]=group;
    if(exact)enclosing.push_back({std::uint32_t(cell),group});
  });
  const auto cell_of=[&](const Vec& p) {
    std::array<std::size_t,3> at{};
    for(unsigned c=0;c<3;++c)at[c]=std::size_t(std::clamp(std::floor((p[c]-low[c])/h),0.,double(cells.size[c]-1)));
    return at[0]+nx*(at[1]+ny*at[2]);
  };
  // Each cell's binding vertex: the nearest (by cell steps) vertex of the surface enclosing its
  // centre, through cells that surface encloses, else the nearest vertex at all.
  std::vector<std::uint32_t> bound(count,kNone);
  std::vector<std::pair<std::uint32_t,std::uint32_t>> queue;
  const auto spread=[&](bool same_group) {
    for(std::size_t head=0;head<queue.size();++head) {
      const auto [cell,vertex]=queue[head];
      const std::size_t i=cell%nx,j=cell/nx%ny,k=cell/(nx*ny);
      const std::array<std::pair<bool,std::size_t>,6> around{{{i>0,cell-1},{i+1<nx,cell+1},{j>0,cell-nx},{j+1<ny,cell+nx},
          {k>0,cell-nx*ny},{k+1<cells.size[2],cell+nx*ny}}};
      for(const auto& [valid,next]:around)
        if(valid && bound[next]==kNone && (!same_group || first[next]==vertex_group[vertex])) {
          bound[next]=vertex;queue.push_back({std::uint32_t(next),vertex});
        }
    }
  };
  for(std::uint32_t v=0;v<mesh.positions.size();++v)if(vertex_group[v]!=kNone) {
    const auto cell=cell_of(mesh.positions[v]);
    if(bound[cell]==kNone && (first[cell]==kNone || first[cell]==vertex_group[v]))bound[cell]=v;
    queue.push_back({std::uint32_t(cell),v});
  }
  spread(true);
  queue.clear();
  for(std::size_t cell=0;cell<count;++cell)if(bound[cell]!=kNone)queue.push_back({std::uint32_t(cell),bound[cell]});
  spread(false);
  queue={};

  Particle3DVolumeWords result;
  Vec sum{};
  const auto entry=[&](std::vector<std::uint32_t>& out,std::size_t cell,std::array<std::uint32_t,5> words) {
    const auto vertex=bound[cell];
    out.push_back(mesh.parts[vertex]);out.push_back(vertex);out.insert(out.end(),words.begin(),words.end());
  };
  const auto packed=[&](std::size_t cell) {
    return std::uint32_t(cell%nx)|std::uint32_t(cell/nx%ny)<<10|std::uint32_t(cell/(nx*ny))<<20;
  };
  const auto centre_of=[&](std::size_t cell) {
    return Vec{low[0]+(double(cell%nx)+.5)*h,low[1]+(double(cell/nx%ny)+.5)*h,low[2]+(double(cell/(nx*ny))+.5)*h};
  };
  const auto add=[&](const Vec& p){for(unsigned c=0;c<3;++c)sum[c]+=p[c];};
  std::vector<std::uint32_t> records,list,used;
  if(volume.fill==Particle3DObjectFill::grid) {
    // Lattice points at whole multiples of Spacing that lie inside.
    const double s=volume.spacing;
    if(!(s>0) || !std::isfinite(s))return std::nullopt;
    Lattice points;points.step=s;
    std::size_t total=1;
    for(unsigned c=0;c<3;++c) {
      const double from=std::ceil(low[c]/s),to=std::floor(high[c]/s);
      if(!(to>=from) || !std::isfinite(from) || !std::isfinite(to))return std::nullopt;
      const double size=to-from+1;
      if(size>double(kParticle3DObjectLatticePoints) || double(total)*size>double(kParticle3DObjectLatticePoints))
        throw std::runtime_error("3D particle Object Volume Grid Spacing is too small: the lattice may span at most "+
            std::to_string(kParticle3DObjectLatticePoints)+" points across the source.");
      points.size[c]=std::uint32_t(size);points.origin[c]=from*s;total*=std::size_t(size);
    }
    std::vector<std::uint8_t> inside(points.count(),0);
    std::size_t found{};
    classify(mesh,points,groups,[&](std::size_t sample,std::uint32_t) {if(!inside[sample]){inside[sample]=1;++found;}});
    if(!found)return std::nullopt;
    check(found*kParticleObjectEntryWords+kSectionWords,maximum_bytes);
    result.entries.reserve(found*kParticleObjectEntryWords);
    const std::size_t px=points.size[0],py=points.size[1];
    for(std::size_t sample=0;sample<inside.size();++sample)if(inside[sample]) {
      const Vec p{points.origin[0]+double(sample%px)*s,points.origin[1]+double(sample/px%py)*s,points.origin[2]+double(sample/(px*py))*s};
      entry(result.entries,cell_of(p),{word(p[0]),word(p[1]),word(p[2]),0,0});add(p);
    }
    result.count=result.fast=std::uint32_t(found);
  } else if(!exact) {
    // Random Fast: every cell whose centre is inside, no surface test.
    std::size_t found{};
    for(const auto value:first)found+=value!=kNone;
    if(!found)return std::nullopt;
    check(found*kParticleObjectEntryWords+kSectionWords,maximum_bytes);
    result.entries.reserve(found*kParticleObjectEntryWords);
    for(std::size_t cell=0;cell<count;++cell)if(first[cell]!=kNone){entry(result.entries,cell,{packed(cell),0,0,0,0});add(centre_of(cell));}
    result.count=result.fast=std::uint32_t(found);
  } else {
    // Random Exact: the triangles touching each cell, grouped by surface. A cell inside a
    // surface that does not touch it is wholly inside; a touched cell keeps the touching
    // surfaces' triangles and whether its centre is inside each, for the kernel's test.
    std::vector<std::pair<std::uint32_t,std::uint32_t>> touching;
    std::size_t total{};
    for(std::uint32_t t=0;t<mesh.triangles.size();++t) {
      const auto& tri=mesh.triangles[t];
      const auto& a=mesh.positions[tri[0]];const auto& b=mesh.positions[tri[1]];const auto& c=mesh.positions[tri[2]];
      std::array<std::size_t,3> from{},to{};
      for(unsigned axis=0;axis<3;++axis) {
        const double top=double(cells.size[axis]-1);
        from[axis]=std::size_t(std::clamp(std::floor((std::min({a[axis],b[axis],c[axis]})-low[axis])/h),0.,top));
        to[axis]=std::size_t(std::clamp(std::floor((std::max({a[axis],b[axis],c[axis]})-low[axis])/h),0.,top));
      }
      total+=(to[0]-from[0]+1)*(to[1]-from[1]+1)*(to[2]-from[2]+1);visits(total);
      for(auto k=from[2];k<=to[2];++k)for(auto j=from[1];j<=to[1];++j)for(auto i=from[0];i<=to[0];++i) {
        const auto cell=i+nx*(j+ny*k);
        if(overlaps(centre_of(cell),.5*h*(1+1e-6),a,b,c)) {
          touching.push_back({std::uint32_t(cell),t});
          if(touching.size()*sizeof(std::uint32_t)>maximum_bytes)check(touching.size(),maximum_bytes);
        }
      }
    }
    std::ranges::sort(touching,[&](const auto& x,const auto& y) {
      return x.first!=y.first?x.first<y.first:mesh.groups[x.second]!=mesh.groups[y.second]?mesh.groups[x.second]<mesh.groups[y.second]:x.second<y.second;
    });
    std::vector<std::uint32_t> inner,outer,compact(mesh.triangles.size(),kNone),centre_groups;
    std::size_t p{},q{};
    for(std::size_t cell=0;cell<count;++cell) {
      centre_groups.clear();
      for(;q<enclosing.size() && enclosing[q].first==cell;++q)centre_groups.push_back(enclosing[q].second);
      const auto begin=p;
      for(;p<touching.size() && touching[p].first==cell;++p) {}
      if(centre_groups.empty() && begin==p)continue;
      const bool wholly=std::ranges::any_of(centre_groups,[&](std::uint32_t g) {
        return std::none_of(touching.begin()+std::ptrdiff_t(begin),touching.begin()+std::ptrdiff_t(p),
            [&](const auto& pair){return mesh.groups[pair.second]==g;});
      });
      auto& out=centre_groups.empty()?outer:inner;
      if(wholly){entry(out,cell,{packed(cell),0,0,0,0});add(centre_of(cell));continue;}
      const auto record=std::uint32_t(records.size()/3);std::uint32_t surfaces{};
      for(auto at=begin;at<p;++surfaces) {
        const auto g=mesh.groups[touching[at].second];const auto from=std::uint32_t(list.size());
        for(;at<p && mesh.groups[touching[at].second]==g;++at) {
          auto& index=compact[touching[at].second];
          if(index==kNone){index=std::uint32_t(used.size());used.push_back(touching[at].second);}
          list.push_back(index);
        }
        records.push_back(std::ranges::find(centre_groups,g)!=centre_groups.end()?1U:0U);
        records.push_back(from);records.push_back(std::uint32_t(list.size())-from);
      }
      entry(out,cell,{packed(cell),record,surfaces,0,0});add(centre_of(cell));
      check(inner.size()+outer.size()+records.size()+list.size()+9*used.size(),maximum_bytes);
    }
    if(inner.empty() && outer.empty())return std::nullopt;
    result.fast=std::uint32_t(inner.size()/kParticleObjectEntryWords);
    result.count=std::uint32_t((inner.size()+outer.size())/kParticleObjectEntryWords);
    result.entries=std::move(inner);result.entries.insert(result.entries.end(),outer.begin(),outer.end());
  }
  for(unsigned c=0;c<3;++c)result.centre[c]=sum[c]/double(result.count);
  auto& out=result.section;
  check(result.entries.size()+kSectionWords+records.size()+list.size()+9*used.size(),maximum_bytes);
  out.reserve(kSectionWords+records.size()+list.size()+9*used.size());
  for(unsigned c=0;c<3;++c)out.push_back(word(low[c]));
  out.push_back(word(h));
  out.push_back(std::uint32_t(kSectionWords));out.push_back(std::uint32_t(kSectionWords+records.size()));
  out.push_back(std::uint32_t(kSectionWords+records.size()+list.size()));out.push_back(0U);
  out.insert(out.end(),records.begin(),records.end());out.insert(out.end(),list.begin(),list.end());
  for(const auto t:used)for(const auto v:mesh.triangles[t])for(const double value:mesh.positions[v])out.push_back(word(value));
  return result;
}
} // namespace vecto::core
