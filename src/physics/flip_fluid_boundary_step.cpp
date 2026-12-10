#include "flip_fluid_internal.hpp"
#include "flip_granular.hpp"
#include <algorithm>
#include <mutex>

namespace vecto::physics::flip {
BoundaryResult step_boundaries(const Settings& s,const std::vector<Particle>& particles,
                               Boundaries& boundaries,double dt,std::stop_token stop,GranularState* granular) {
  BoundaryResult out;Body none;none.enabled=false;
  if(!valid_input(s,particles,none,dt)||boundaries.bodies.size()>max_boundary_bodies) {
    out.fluid.diagnostic="Invalid or over-budget fluid boundary input";return out;
  }
  Grid grid{s,none,{},{},{},&boundaries,{}};
  GridStorageLease lease(grid);
  if(!prepare(grid,particles,out.fluid,stop))return out;
  for(auto& face:grid.faces)if(face.mass>0)face.velocity+=(face.axis?s.gravity.y:s.gravity.x)*dt;
  if(granular){granular_targets(grid,particles,dt);granular_warm_active_set(grid,*granular);}
  if(!project_boundaries(grid,boundaries,out,stop))return out;
  if(granular)granular_keep_active_set(grid,*granular);
  const bool grains=s.material==core::PhysicsFluidMaterial::granular;
  if(grains&&granular&&!out.pressure.empty())granular_friction(grid,out.pressure,*granular,dt,out.impulses);
  const auto spin=node_spin(grid);
  prepare_transport(grid);
  const auto after=predict_boundaries(boundaries,dt);
  const auto bounds=swept_boundary_bounds(boundaries.polygons,after);
  const BoundaryIndex index(bounds,s.cell_size);
  out.fluid.particles.resize(particles.size());
  const double epsilon=s.cell_size*1e-5;
  // Particles are independent here. Each range writes its own outputs and
  // reports its first CFL failure; the lowest failing index wins, as in order.
  std::vector<std::size_t> corrections(particles.size() ? particles.size() : 1);
  std::vector<std::pair<std::size_t,double>> failures;std::mutex failed;
  for_ranges(s,particles.size(),[&](std::size_t begin,std::size_t end) {
    std::size_t swept{};
    for(std::size_t i=begin;i<end;++i) {
      if(stop.stop_requested())break;
      auto p=particles[i];const auto pic=sample(grid,grid.stencils[i],false);
      const auto flip=add(p.velocity,sample(grid,grid.stencils[i],true));
      p.velocity=add(mul(flip,s.flip_ratio),mul(pic,1-s.flip_ratio));
      p.angle+=sample_spin(grid,spin,p.position)*dt;
      const auto first=transport_velocity(grid,p.position);
      const auto transport=transport_velocity(grid,add(p.position,mul(first,dt*.5)));
      const double limit=s.cell_size*.5/dt,speed=std::max(dot(transport,transport),dot(p.velocity,p.velocity));
      if(!std::isfinite(dot(p.velocity,p.velocity))||!(speed<=limit*limit)) {
        std::lock_guard lock(failed);
        failures.emplace_back(i,std::max(length(transport),length(p.velocity))*dt/s.cell_size);break;
      }
      bool corrected{};
      p.position=sweep_boundaries(p.position,add(p.position,mul(transport,dt)),boundaries.polygons,after,bounds,epsilon,corrected,&index,&s);
      const auto unclamped=p.position;
      p.position=clamp_to_tank(s,p.position,epsilon);
      if(corrected||p.position!=unclamped)++swept;
      out.fluid.particles[i]=p;
    }
    corrections[begin]=swept;
  });
  if(stop.stop_requested()){out.fluid.cancelled=true;out.fluid.particles.clear();return out;}
  
  if(granular&&failures.empty())granular_separate(s,out.fluid.particles,[&](Point from,Point to) {
    // Far from every collider (none overlaps the 3x3 cells around the grain,
    // which bounds a substep of collider motion) only the tank walls apply.
    const int cx=std::clamp(int(from.x/s.cell_size),0,s.columns-1),cy=std::clamp(int(from.y/s.cell_size),0,s.rows-1);
    bool near{};
    for(int y=std::max(0,cy-1);y<=std::min(s.rows-1,cy+1)&&!near;++y)for(int x=std::max(0,cx-1);x<=std::min(s.columns-1,cx+1);++x)
      if(!grid.boundary_cells[std::size_t(y*s.columns+x)].empty()){near=true;break;}
    bool corrected{};auto p=to;
    if(near)p=sweep_boundaries(from,to,after,after,bounds,epsilon,corrected,&index,&s);
    return clamp_to_tank(s,p,epsilon);
  });
  
  if(!failures.empty()) {
    const auto first=std::ranges::min(failures);
    out.fluid.diagnostic="FLIP CFL budget exhausted; increase shared substeps (travel "+std::to_string(first.second)+" cells)";
    out.fluid.retry_shorter=true;
    out.fluid.particles.clear();return out;
  }
  for(const auto swept:corrections)out.fluid.metrics.swept_corrections+=int(swept);
  for(const auto& c:grid.cells)out.fluid.metrics.scratch_bytes+=c.boundary.capacity()*sizeof(BoundaryTerm);
  out.fluid.metrics.scratch_bytes+=spin.capacity()*sizeof(double)+out.pressure.capacity()*sizeof(double);
  if(granular)out.fluid.metrics.scratch_bytes+=granular->bytes()+granular->bytes()/2;
  for(const auto& f:grid.faces)out.fluid.metrics.scratch_bytes+=f.boundary.capacity()*sizeof(BoundaryTerm);
  for(const auto& c:grid.boundary_cells)out.fluid.metrics.scratch_bytes+=c.capacity()*sizeof(std::size_t)+sizeof(c);
  out.fluid.metrics.scratch_bytes+=boundaries.bodies.size()*sizeof(response::Motion)*8;
  out.fluid.metrics.scratch_bytes+=bounds.capacity()*sizeof(BoundaryBounds);
  // The rare union-exit correction keeps covered-edge intervals and endpoints
  // for one edge at a time; capacity growth is bounded by the polygon count.
  out.fluid.metrics.scratch_bytes+=boundaries.polygons.size()*8*sizeof(double)+4*sizeof(double);
  if(out.fluid.metrics.scratch_bytes>max_scratch_bytes)out.fluid.diagnostic="Fluid boundary scratch budget exhausted";
  return out;
}
} // namespace vecto::physics::flip
