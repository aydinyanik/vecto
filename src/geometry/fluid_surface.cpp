#include "vecto/geometry/fluid_surface.hpp"
#include "sdf_blend_internal.hpp"
#include "point_math.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace vecto::geometry {
namespace {
constexpr std::size_t kWorkBudget=32*1024*1024;
sdf_detail::Grid bounded_grid(core::Point low,core::Point high,double h) {
  const double width=std::ceil((high.x-low.x)/h)+1,height=std::ceil((high.y-low.y)/h)+1;
  if(!std::isfinite(width*height)||width*height>1048576)throw std::runtime_error("FLIP: surface grid exceeds its budget; increase Surface Tolerance");
  return {low.x,low.y,h,std::size_t(width),std::size_t(height)};
}
sdf_detail::Grid surface_grid(core::Point tank,double h) {
  const double width=std::ceil(tank.x/h)+2,height=std::ceil(tank.y/h)+2;
  if(!std::isfinite(width*height)||width*height>262144)throw std::runtime_error("FLIP: surface grid exceeds its budget; increase Surface Tolerance");
  return {-h,-h,h,std::size_t(width),std::size_t(height)};
}
// Visits the nodes within `radius` of `center`, row by row along the disc's chord.
template<class Visit> void disc_nodes(const sdf_detail::Grid& grid,core::Point center,double radius,std::size_t& work,Visit&& visit) {
  const double h=grid.cell_size;
  // Node coordinates relative to the grid origin.
  const double cx=(center.x-grid.origin_x)/h,cy=(center.y-grid.origin_y)/h,r=radius/h;
  if(cx+r<0||cy+r<0||cx-r>double(grid.width-1)||cy-r>double(grid.height-1))return;
  const auto x0=std::size_t(std::max(0.,std::floor(cx-r))),y0=std::size_t(std::max(0.,std::floor(cy-r)));
  const auto x1=std::size_t(std::min(double(grid.width-1),std::ceil(cx+r))),y1=std::size_t(std::min(double(grid.height-1),std::ceil(cy+r)));
  if(x0>x1||y0>y1)return;
  work+=(x1-x0+1)*(y1-y0+1);
  if(work>kWorkBudget)throw std::runtime_error("FLIP: surface reconstruction exceeds its work budget");
  for(auto y=y0;y<=y1;++y) {
    // Only this row's chord of the disc (plus one guard node) can be inside it.
    const double dy=grid.origin_y+double(y)*h-center.y,chord=radius*radius-dy*dy;
    if(chord<0)continue;
    const double half=std::sqrt(chord)/h;
    const auto from=std::max(x0,std::size_t(std::max(0.,std::floor(cx-half)-1)));
    const auto to=std::min(x1,std::size_t(std::max(0.,std::ceil(cx+half)+1)));
    for(auto x=from;x<=to;++x)visit(x,y,core::Point{grid.origin_x+double(x)*h-center.x,dy});
  }
}
// Tank walls and colliders bound every reconstruction. `field` is in node
// units and negative inside the material.
core::CanonicalPath finish(const sdf_detail::Grid& grid,sdf_detail::SampledGrid& field,core::Point tank,
    std::span<const core::PhysicsFluidSolid> solids,std::size_t work) {
  core::CanonicalPath path;const double h=grid.cell_size;const std::size_t stride=grid.width;
  for(std::size_t y=0;y<grid.height;++y)for(std::size_t x=0;x<grid.width;++x) {
    const core::Point p{grid.origin_x+double(x)*h,grid.origin_y+double(y)*h};
    auto& value=field.values[y*stride+x];
    value=std::max(value,std::max({-p.x,-p.y,p.x-tank.x,p.y-tank.y})/h);
  }
  for(const auto& solid:solids) {
    if(solid.vertices.size()<3)continue;
    auto low=solid.vertices.front(),high=low;
    for(auto p:solid.vertices){low={std::min(low.x,p.x),std::min(low.y,p.y)};high={std::max(high.x,p.x),std::max(high.y,p.y)};}
    const auto first_node = [&](double value, double origin, std::size_t count) {
      return static_cast<int>(std::clamp(
          std::floor((value - origin) / h) - 1.0,
          0.0, static_cast<double>(count)));
    };
    const auto last_node = [&](double value, double origin, std::size_t count) {
      return static_cast<int>(std::clamp(
          std::ceil((value - origin) / h) + 1.0,
          -1.0, static_cast<double>(count) - 1.0));
    };
    const int x0 = first_node(low.x, grid.origin_x, grid.width);
    const int y0 = first_node(low.y, grid.origin_y, grid.height);
    const int x1 = last_node(high.x, grid.origin_x, grid.width);
    const int y1 = last_node(high.y, grid.origin_y, grid.height);
    // Edge lengths are per solid, not per sampled cell.
    std::array<double,64> inverse{};const auto edges=std::min<std::size_t>(solid.vertices.size(),inverse.size());
    for(std::size_t i=0;i<edges;++i) {
      const auto a=solid.vertices[i],b=solid.vertices[(i+1)%solid.vertices.size()];
      inverse[i]=1/std::max(1e-12,std::hypot(b.x-a.x,b.y-a.y));
    }
    for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x) {
      double distance=-1e30;const core::Point p{grid.origin_x+x*h,grid.origin_y+y*h};
      for(std::size_t i=0;i<solid.vertices.size();++i) {
        if(++work>kWorkBudget)throw std::runtime_error("FLIP: surface collider clipping exceeds its work budget");
        const auto a=solid.vertices[i],b=solid.vertices[(i+1)%solid.vertices.size()];
        const double dx=b.x-a.x,dy=b.y-a.y;
        const double length=i<edges?inverse[i]:1/std::max(1e-12,std::hypot(dx,dy));
        distance=std::max(distance,(dy*(p.x-a.x)-dx*(p.y-a.y))*length);
      }
      auto& value=field.values[std::size_t(y)*stride+std::size_t(x)];value=std::max(value,-distance/h);
    }
  }
  const auto contours=sdf_detail::marching_contours(grid,field);
  path.fill_rule=core::FillRule::non_zero;
  std::size_t segments{};
  for(const auto& contour:contours) {
    segments+=contour.size();if(segments>65536)throw std::runtime_error("FLIP: surface contour exceeds its segment budget");
    if(contour.size()<3)continue;
    path.elements.push_back({core::PathVerb::move,{{contour.front().point,{},{}}}});
    for(std::size_t i=1;i<contour.size();++i)path.elements.push_back({core::PathVerb::line,{{contour[i].point,{},{}}}});
    path.elements.push_back({core::PathVerb::close,{}});
  }
  point_math::update_bounds(path);return path;
}
} // namespace
core::CanonicalPath fluid_surface(std::span<const core::PhysicsFluidParticle> particles,
    core::Point tank,double smoothing,double tolerance,std::span<const core::PhysicsFluidSolid> solids,double weight) {
  if(particles.empty()||!(weight>0))return {};
  const auto grid=surface_grid(tank,tolerance);
  sdf_detail::SampledGrid field;
  field.values.assign(grid.width*grid.height,.5);
  field.active_cells.assign((grid.width-1)*(grid.height-1),1);
  std::size_t work{};
  for(const auto& p:particles) {
    const double radius=std::sqrt(p.area)*1.6*smoothing;
    const double normalization=weight*3*p.area/(std::numbers::pi*radius*radius);
    const double inverse=1/(radius*radius);
    disc_nodes(grid,p.position,radius,work,[&](std::size_t x,std::size_t y,core::Point d) {
      const double w=std::max(0.,1-(d.x*d.x+d.y*d.y)*inverse);
      field.values[y*grid.width+x]-=normalization*w*w;
    });
  }
  return finish(grid,field,tank,solids,work);
}
core::CanonicalPath granular_surface(std::span<const core::PhysicsFluidParticle> particles,
    core::Point tank,double grain_scale,double smoothing,double tolerance,std::span<const core::PhysicsFluidSolid> solids,double weight) {
  if(particles.empty()||!(weight>0))return {};
  // Closing radius: pores and gaps narrower than about a grain diameter are
  // below what the grid resolves and close; wider ones stay open.
  double mean{},largest{};core::Point low{1e300,1e300},high{-1e300,-1e300};
  for(const auto& p:particles) {
    const double radius=grain_scale*std::sqrt(p.area/std::numbers::pi);mean+=radius;largest=std::max(largest,radius);
    low={std::min(low.x,p.position.x),std::min(low.y,p.position.y)};high={std::max(high.x,p.position.x),std::max(high.y,p.position.y)};
  }
  const double closing=2*smoothing*mean/double(particles.size());
  // Grains sit far below the tank resolution: sample the grains' own bounds,
  // at least two nodes per grain radius; exact boundary distances keep the
  // outline smooth between nodes.
  // Coarser sampling only when the grains' bounds would exceed the node budget.
  constexpr double budget=1048576;
  double h=std::min(tolerance,mean/double(particles.size())/2);
  for(int attempt=0;attempt<8;++attempt) {
    const double reach=largest+1.5*closing+3*h;
    const double nodes=((high.x-low.x+2*reach)/h+2)*((high.y-low.y+2*reach)/h+2);
    if(nodes<=budget*.95)break;
    h*=std::sqrt(nodes/(budget*.9));
  }
  const double margin=largest+closing+3*h;
  const auto grid=bounded_grid({std::max(-h,low.x-margin),std::max(-h,low.y-margin)},
      {std::min(tank.x+h,high.x+margin),std::min(tank.y+h,high.y+margin)},h);
  const auto count=grid.width*grid.height;
  // Distance to the union of grain discs, near the discs.
  std::vector<double> distance(count,1e30);
  std::size_t work{};
  for(const auto& p:particles) {
    const double radius=weight*grain_scale*std::sqrt(p.area/std::numbers::pi);
    disc_nodes(grid,p.position,radius+closing+2*h,work,[&](std::size_t x,std::size_t y,core::Point d) {
      auto& value=distance[y*grid.width+x];const double squared=d.x*d.x+d.y*d.y,bound=value+radius;
      if(bound>0&&squared>=bound*bound)return; // cannot get closer: skip the root
      value=std::min(value,std::sqrt(squared)-radius);
    });
  }
  // Nodes past the exact band are deep free space; a two-pass chamfer from
  // the band gives their depth, which only matters until it saturates.
  {
    const std::size_t w=grid.width;const double diagonal=h*std::numbers::sqrt2;
    std::vector<unsigned char> exact(count);for(std::size_t i=0;i<count;++i)exact[i]=distance[i]<1e29;
    const auto relax=[&](std::size_t at,std::size_t from,double step){if(!exact[at])distance[at]=std::min(distance[at],distance[from]+step);};
    for(std::size_t y=0;y<grid.height;++y)for(std::size_t x=0;x<w;++x) {
      const auto at=y*w+x;
      if(x)relax(at,at-1,h);
      if(y){relax(at,at-w,h);if(x)relax(at,at-w-1,diagonal);if(x+1<w)relax(at,at-w+1,diagonal);}
    }
    for(std::size_t y=grid.height;y-->0;)for(std::size_t x=w;x-->0;) {
      const auto at=y*w+x;
      if(x+1<w)relax(at,at+1,h);
      if(y+1<grid.height){relax(at,at+w,h);if(x+1<w)relax(at,at+w+1,diagonal);if(x)relax(at,at+w-1,diagonal);}
    }
    work+=2*count;
  }
  // Closing = complement of the free space (D >= closing) dilated by the
  // closing radius. Sample the free-space boundary where D crosses the radius
  // along grid edges. Each sample dilates by up to twice the depth of its own
  // free-space region within reach, so a pore that barely opens appears as a dot and
  // widens with the gap instead of popping in at the full radius; open space
  // beside a grain is deep, keeping lone grains and surfaces exact.
  std::vector<core::Point> boundary;std::vector<double> reach;std::vector<std::uint32_t> owner;
  // Connected free-space regions: a pore's depth counts only within its own
  // region, never across sand to the open space outside.
  std::vector<std::uint32_t> region(count,0);
  {
    std::uint32_t next{};std::vector<std::size_t> stack;
    for(std::size_t seed=0;seed<count;++seed)if(distance[seed]>=closing&&!region[seed]) {
      region[seed]=++next;stack.assign(1,seed);
      while(!stack.empty()) {
        const auto at=stack.back();stack.pop_back();const auto x=at%grid.width,y=at/grid.width;
        const auto visit=[&](std::size_t other){if(distance[other]>=closing&&!region[other]){region[other]=next;stack.push_back(other);}};
        if(x>0)visit(at-1);
        if(x+1<grid.width)visit(at+1);
        if(y>0)visit(at-grid.width);
        if(y+1<grid.height)visit(at+grid.width);
      }
    }
    work+=count;
  }
  const auto node=[&](std::size_t x,std::size_t y){return core::Point{grid.origin_x+double(x)*h,grid.origin_y+double(y)*h};};
  const auto crossing=[&](std::size_t a,std::size_t b,core::Point pa,core::Point pb) {
    // Nodes past the rasterized band hold a sentinel; the band covers every
    // crossing, so clamping both ends keeps the interpolation exact there.
    const double da=std::min(distance[a]-closing,2*h),db=std::min(distance[b]-closing,2*h);
    if((da<0)==(db<0))return;
    const double t=da/(da-db);
    boundary.push_back({pa.x+(pb.x-pa.x)*std::clamp(t,0.,1.),pa.y+(pb.y-pa.y)*std::clamp(t,0.,1.)});
    owner.push_back(region[da>=0?a:b]);
  };
  for(std::size_t y=0;y<grid.height;++y)for(std::size_t x=0;x<grid.width;++x) {
    const auto at=y*grid.width+x;
    if(x+1<grid.width)crossing(at,at+1,node(x,y),node(x+1,y));
    if(y+1<grid.height)crossing(at,at+grid.width,node(x,y),node(x,y+1));
  }
  const double bin=closing+h;
  const int columns=std::max(1,int(std::ceil(double(grid.width)*h/bin))),rows=std::max(1,int(std::ceil(double(grid.height)*h/bin)));
  const auto bin_of=[&](core::Point p){
    return std::clamp(int((p.y-grid.origin_y)/bin),0,rows-1)*columns+std::clamp(int((p.x-grid.origin_x)/bin),0,columns-1);
  };
  const int window=int(std::ceil(closing/h))+1;
  reach.resize(boundary.size());
  for(std::size_t i=0;i<boundary.size();++i) {
    const auto b=boundary[i];double depth{};
    const int cx=int(std::round((b.x-grid.origin_x)/h)),cy=int(std::round((b.y-grid.origin_y)/h));
    // The reach saturates at half the closing depth; open space beside the
    // surface reaches it within a node or two.
    for(int y=std::max(0,cy-window);y<=std::min(int(grid.height)-1,cy+window)&&depth<closing*.5;++y)
      for(int x=std::max(0,cx-window);x<=std::min(int(grid.width)-1,cx+window);++x) {
        const auto q=node(std::size_t(x),std::size_t(y));
        const auto at=std::size_t(y)*grid.width+std::size_t(x);
        if(region[at]!=owner[i]||(q.x-b.x)*(q.x-b.x)+(q.y-b.y)*(q.y-b.y)>closing*closing)continue;
        depth=std::max(depth,distance[at]-closing);
      }
    work+=std::size_t(2*window+1)*(2*window+1);
    reach[i]=std::min(closing,2*depth);
  }
  std::vector<std::uint32_t> start(std::size_t(columns)*rows+1),order(boundary.size());
  for(const auto& p:boundary)++start[std::size_t(bin_of(p))+1];
  for(std::size_t i=1;i<start.size();++i)start[i]+=start[i-1];
  {auto cursor=start;for(std::size_t i=0;i<boundary.size();++i)order[cursor[std::size_t(bin_of(boundary[i]))]++]=std::uint32_t(i);}
  sdf_detail::SampledGrid field;
  field.values.resize(count);
  field.active_cells.assign((grid.width-1)*(grid.height-1),1);
  const double limit=(closing+h)/h;
  for(std::size_t y=0;y<grid.height;++y)for(std::size_t x=0;x<grid.width;++x) {
    const auto at=y*grid.width+x;
    if(distance[at]>=closing){field.values[at]=limit;continue;} // free space
    const auto p=node(x,y);const int b=bin_of(p),bx=b%columns,by=b/columns;
    double hole=-bin;
    for(int j=std::max(0,by-1);j<=std::min(rows-1,by+1);++j)for(int i=std::max(0,bx-1);i<=std::min(columns-1,bx+1);++i) {
      const auto cell=std::size_t(j*columns+i);work+=start[cell+1]-start[cell];
      for(auto k=start[cell];k<start[cell+1];++k) {
        const auto index=order[k];const double gain=reach[index]-hole;if(gain<=0)continue;
        const auto q=boundary[index];const double squared=(q.x-p.x)*(q.x-p.x)+(q.y-p.y)*(q.y-p.y);
        if(squared>=gain*gain)continue; // cannot raise the hole value: skip the root
        hole=reach[index]-std::sqrt(squared);
      }
    }
    if(work>kWorkBudget)throw std::runtime_error("FLIP: surface reconstruction exceeds its work budget");
    field.values[at]=std::clamp(hole/h,-limit,limit);
  }
  return finish(grid,field,tank,solids,work);
}
} // namespace vecto::geometry
