#include "flip_fluid_pressure_system.hpp"
#include <algorithm>
#include <numeric>
#include <limits>
#include <sstream>

namespace vecto::physics::flip {
namespace {
constexpr std::array<double,4> signs{-1,1,-1,1};
double inner(const std::vector<double>& a,const std::vector<double>& b) {
  return std::inner_product(a.begin(),a.end(),b.begin(),0.);
}
double rate(std::span<const BoundaryTerm> terms,std::span<const response::Motion> velocities) {
  double value{};for(const auto& term:terms) {
    const auto v=velocities[term.body];value+=dot(term.jacobian.linear,v.linear)+term.jacobian.angular*v.angular;
  }return value;
}
std::vector<response::Motion> transpose(const Grid& grid,const std::vector<double>& pressure) {
  std::vector<response::Motion> result(grid.boundaries->bodies.size());
  for(std::size_t i=0;i<pressure.size();++i)for(const auto& term:grid.cells[i].boundary) {
    auto& value=result[term.body];value.linear=add(value.linear,mul(term.jacobian.linear,pressure[i]));
    value.angular+=term.jacobian.angular*pressure[i];
  }return result;
}
std::vector<double> divergence(const Grid& grid,std::span<const response::Motion> velocities) {
  std::vector<double> out(grid.cells.size());
  for(std::size_t i=0;i<out.size();++i)if(grid.cells[i].active) {
    const auto& cell=grid.cells[i];out[i]=rate(cell.boundary,velocities)-cell.target;
    for(int k=0;k<4;++k){const auto& f=grid.faces[cell.faces[k]];out[i]+=signs[k]*f.open*f.velocity;}
  }return out;
}
void gauges(Grid& grid,const BoundaryResponse& response,Metrics& metrics) {
  std::vector<bool> visited(grid.cells.size());std::vector<int> component;
  for(std::size_t seed=0;seed<grid.cells.size();++seed)if(grid.cells[seed].active&&!visited[seed]) {
    component={int(seed)};visited[seed]=true;bool air=false;
    std::vector<response::Motion> sum(grid.boundaries->bodies.size());
    for(std::size_t n=0;n<component.size();++n) {
      const auto& cell=grid.cells[component[n]];
      for(const auto& term:cell.boundary){auto& v=sum[term.body];v.linear=add(v.linear,term.jacobian.linear);v.angular+=term.jacobian.angular;}
      for(const auto id:cell.faces) {
        const auto& f=grid.faces[id];if(f.open<=1e-12)continue;
        const int other=f.negative==component[n]?f.positive:f.negative;
        if(other<0||!grid.cells[other].active){air=true;continue;}
        if(!visited[other]){visited[other]=true;component.push_back(other);}
      }
    }
    if(!air) {
      const auto motion=response.apply(sum);double norm{};
      for(const auto& v:motion)norm+=length(v.linear)+std::abs(v.angular);
      if(norm<1e-12){grid.cells[seed].gauge=true;++metrics.gauges;}
    }
  }
}
}
namespace {
constexpr std::size_t pressure_history_limit=8;
constexpr int granular_rounds=8;
constexpr int body_space_sweeps=256;
// Over-relaxed projected Gauss-Seidel: redundant piled contacts settle in far
// fewer sweeps than at 1, and the projection keeps every bound exact.
constexpr double body_space_relaxation=1.3;
// Coupled pivoting that has not settled in this many passes switches to the
// body-space solve: each further pivot rebuilds the constrained mobility.
constexpr std::size_t body_space_after=3;
// The unit-impulse liquid responses only shape the row impulses; the final
// liquid solve under those impulses keeps the full pressure tolerance.
constexpr double body_space_column_tolerance=1e-3;
// One liquid operator per thread: contact passes and the body-space solve of a
// substep share its factorization.
thread_local PressureSystem pressure_system;
// Granular incompressibility is unilateral: grains may separate (pressure only
// pushes) and loose cells may compress up to their packing allowance. The
// unknown is the negated physical pressure impulse, so a positive value pulls.
// Remove cells that pulled, readmit occupied cells that the accepted flow
// compresses past their allowance (only in early rounds, so the set cannot
// cycle), and report whether the active set changed. A packing liquid applies
// this to its loose cells only; packed liquid stays incompressible.
bool granular_active_set(Grid& grid,const BoundaryResult& out,int& rounds) {
  const bool grains=grid.settings.material==core::PhysicsFluidMaterial::granular;
  if((!grains&&!grid.settings.packing)||rounds>=granular_rounds)return false;
  double speed{};for(const auto& f:grid.faces)if(f.mass>0)speed=std::max(speed,std::abs(f.velocity));
  const double tolerance=1e-4*grid.settings.cell_size*std::max(speed,1e-3);
  bool changed{};
  for(std::size_t i=0;i<grid.cells.size();++i) {
    auto& cell=grid.cells[i];if(cell.fill<=0||(!grains&&cell.target>=0))continue;
    if(cell.active) {
      if(out.pressure[i]>0){cell.active=false;changed=true;}
      continue;
    }
    if(rounds>=granular_rounds/2)continue;
    double flux=rate(cell.boundary,out.fluid.integration_velocities);
    for(int k=0;k<4;++k){const auto& f=grid.faces[cell.faces[k]];flux+=signs[k]*f.open*f.velocity;}
    if(flux<cell.target-tolerance){cell.active=true;changed=true;}
  }
  if(changed)++rounds;
  return changed;
}
bool project_response(Grid& grid,const Boundaries& boundaries,const BoundaryResponse& response,BoundaryResult& out,
                      std::vector<std::vector<double>>& history,std::uint64_t generation,std::stop_token stop) {
  auto velocity=response.baseline();
  gauges(grid,response,out.fluid.metrics);
  auto rhs=divergence(grid,velocity);const double initial=std::sqrt(inner(rhs,rhs));
  if(!std::isfinite(initial)){out.fluid.diagnostic="Non-finite boundary flux";return false;}
  const auto count=rhs.size();std::vector<double> pressure(count),r=rhs,z(count),p(count),q(count),diagonal(count);
  double flux_scale{};
  for(std::size_t i=0;i<count;++i) {
    const auto& cell=grid.cells[i];
    double flux=std::abs(rate(cell.boundary,velocity));
    for(const auto id:cell.faces)flux+=std::abs(grid.faces[id].open*grid.faces[id].velocity);
    flux_scale+=flux*flux;
    if(!cell.active||cell.gauge){r[i]=0;diagonal[i]=1;continue;}
    for(const auto& term:cell.boundary) {
      const auto& body=boundaries.bodies[term.body];
      diagonal[i]+=dot(term.jacobian.linear,term.jacobian.linear)*body.inverse_mass+
                   term.jacobian.angular*term.jacobian.angular*body.inverse_inertia;
    }
    for(auto id:cell.faces){const auto& f=grid.faces[id];if(f.mass>0)diagonal[i]+=f.open*f.open/f.mass;}
    if(!(diagonal[i]>0)){out.fluid.diagnostic="Unresolved isolated boundary cell";return false;}
  }
  flux_scale=std::sqrt(flux_scale);
  const double tolerance=std::max(grid.settings.pressure_tolerance*std::max(initial,1e-12),
                                 256*std::numeric_limits<double>::epsilon()*flux_scale);
  auto pressure_at=[&](const std::vector<double>& values,int i){return i<0?0.:values[i];};
  auto& system=pressure_system;system.build(grid,diagonal,response,boundaries.bodies.size(),generation);
  std::vector<response::Motion> wrench(boundaries.bodies.size());
  // Contact pivots change only the boundary response, not the liquid grid. Reuse
  // its few independent pressure fields as an initial Galerkin correction. The
  // ordinary residual test and PCG still enforce the unchanged physical tolerance.
  // Every vector below lives on the unknown cells only (local order).
  thread_local std::vector<double> x,remaining,lz,lp,lq;
  system.gather(pressure,x);system.gather(r,remaining);
  std::vector<std::vector<double>> basis,images;
  for(auto& previous:history) {
    if(stop.stop_requested()){out.fluid.cancelled=true;return false;}
    std::vector<double> direction,image;system.gather(previous,direction);
    system.apply(grid,response,direction,image,wrench);const double original_energy=system.inner(direction,image);
    for(int repeat=0;repeat<2;++repeat)for(std::size_t j=0;j<basis.size();++j) {
      const double coefficient=system.inner(basis[j],image);
      for(std::size_t k=0;k<direction.size();++k){direction[k]-=coefficient*basis[j][k];image[k]-=coefficient*images[j][k];}
    }
    const double energy=system.inner(direction,image);
    if(!(energy>1e-10*std::max(original_energy,1e-30)))continue;
    const double scale=1/std::sqrt(energy);
    for(std::size_t k=0;k<direction.size();++k){direction[k]*=scale;image[k]*=scale;}
    const double coefficient=system.inner(direction,remaining);
    for(std::size_t k=0;k<direction.size();++k){x[k]+=coefficient*direction[k];remaining[k]-=coefficient*image[k];}
    basis.push_back(std::move(direction));images.push_back(std::move(image));
  }
  history.clear();
  for(const auto& direction:basis){history.emplace_back(count,0.);system.scatter(direction,history.back());}
  system.solve(remaining,lz);
  lp=lz;double rz=system.inner(remaining,lz);
  while(std::sqrt(system.inner(remaining,remaining))>tolerance&&out.fluid.metrics.iterations<grid.settings.pressure_iterations) {
    if(stop.stop_requested()){out.fluid.cancelled=true;return false;}
    system.apply(grid,response,lp,lq,wrench);
    const double denominator=system.inner(lp,lq);
    if(!(denominator>0)){out.fluid.diagnostic="Boundary pressure system lost positive definiteness";return false;}
    const double alpha=rz/denominator;
    for(std::size_t k=0;k<x.size();++k){x[k]+=alpha*lp[k];remaining[k]-=alpha*lq[k];}
    system.solve(remaining,lz);
    const double next=system.inner(remaining,lz),beta=next/rz;for(std::size_t k=0;k<x.size();++k)lp[k]=lz[k]+beta*lp[k];rz=next;
    ++out.fluid.metrics.iterations;
  }
  system.scatter(x,pressure);system.scatter(remaining,r);out.pressure=pressure;
  if(std::sqrt(inner(r,r))>tolerance){out.fluid.diagnostic="Boundary pressure iteration budget exhausted";return false;}
  if(history.size()==pressure_history_limit)history.erase(history.begin());
  history.push_back(pressure);
  out.impulses=transpose(grid,pressure);
  for(auto& impulse:out.impulses){impulse.linear=mul(impulse.linear,-1);impulse.angular=-impulse.angular;}
  const auto motion=response.apply(out.impulses);
  Point balance{};double torque{};
  for(std::size_t i=0;i<velocity.size();++i) {
    velocity[i].linear=add(velocity[i].linear,motion[i].linear);velocity[i].angular+=motion[i].angular;
    balance=add(balance,out.impulses[i].linear);torque+=cross(boundaries.bodies[i].center,out.impulses[i].linear)+out.impulses[i].angular;
  }
  out.fluid.metrics.pressure_impulse=balance;
  for(auto& f:grid.faces)if(f.mass>0) {
    const double impulse=-f.open*(pressure_at(pressure,f.negative)-pressure_at(pressure,f.positive));
    f.velocity+=impulse/f.mass;const Point vector=f.axis?Point{0,impulse}:Point{impulse,0};
    balance=add(balance,vector);torque+=cross(f.center,vector);
  }
  for(std::size_t i=0;i<count;++i) {
    out.fluid.metrics.wall_impulse=sub(out.fluid.metrics.wall_impulse,mul(grid.cells[i].wall.linear,pressure[i]));
    out.fluid.metrics.wall_torque-=grid.cells[i].wall.angular*pressure[i];
  }
  out.fluid.metrics.projection_balance=add(balance,out.fluid.metrics.wall_impulse);
  out.fluid.metrics.projection_torque_balance=torque+out.fluid.metrics.wall_torque;
  const auto residual=divergence(grid,velocity);
  out.fluid.metrics.divergence=std::sqrt(inner(residual,residual));
  out.fluid.metrics.relative_residual=out.fluid.metrics.divergence/std::max({initial,1e-12,tolerance/grid.settings.pressure_tolerance});
  if(!std::isfinite(out.fluid.metrics.relative_residual)||out.fluid.metrics.relative_residual>20*grid.settings.pressure_tolerance) {
    std::ostringstream message;message<<"General collider continuity did not converge (input "<<initial
        <<", residual "<<out.fluid.metrics.divergence<<", gauges "<<out.fluid.metrics.gauges<<")";
    out.fluid.diagnostic=message.str();return false;
  }
  out.fluid.integration_velocities=std::move(velocity);
  return true;
}
double component(const response::Motion& m,int axis){return axis==0?m.linear.x:axis==1?m.linear.y:m.angular;}
void add_component(response::Motion& m,int axis,double value){(axis==0?m.linear.x:axis==1?m.linear.y:m.angular)+=value;}
// Coupled pivoting changes one contact per liquid solve and cycles when piled
// bodies touch through hundreds of redundant convex-piece contacts. The liquid
// is linear in the body motion, so its exact added mass fits the few mobile
// body axes: fix the bounded rows, map a unit impulse on each axis through the
// coupled liquid (one solve per wet axis), solve every contact, friction and
// bounded row by projected Gauss-Seidel in that space, then solve the liquid
// once under the resulting row impulses.
bool solve_body_space(Grid& grid,Boundaries& boundaries,BoundaryResponse& response,BoundaryResult& out,
                      std::vector<std::vector<double>>& history,std::uint64_t generation,
                      const std::vector<double>& original,int& iterations,std::stop_token stop) {
  const auto reset=[&] {
    for(std::size_t i=0;i<original.size();++i)grid.faces[i].velocity=original[i];
    for(auto& cell:grid.cells)cell.gauge=false;
  };
  const auto& axes=response.mobility_axes();const auto& rows=boundaries.rows;const auto n=axes.size();
  std::vector<double> impulse(rows.size());
  response.fix(impulse);reset();
  if(!project_response(grid,boundaries,response,out,history,generation,stop))return false;
  iterations+=out.fluid.metrics.iterations;
  auto velocity=out.fluid.integration_velocities;
  // mobility[a*n+b]: velocity on axis b per unit impulse on axis a, liquid included.
  std::vector<double> mobility(n*n);
  auto& system=pressure_system;
  std::vector<response::Motion> unit(boundaries.bodies.size()),wrench(boundaries.bodies.size());
  std::vector<double> cells(grid.cells.size()),pressure(grid.cells.size()),x,remaining,lz,lp,lq;
  for(std::size_t a=0;a<n;++a) {
    if(stop.stop_requested()){out.fluid.cancelled=true;return false;}
    std::fill(unit.begin(),unit.end(),response::Motion{});add_component(unit[axes[a].first],axes[a].second,1);
    auto motion=response.apply(unit);
    std::fill(cells.begin(),cells.end(),0.);bool wet{};
    for(std::size_t i=0;i<cells.size();++i)if(grid.cells[i].active&&!grid.cells[i].gauge) {
      cells[i]=rate(grid.cells[i].boundary,motion);wet|=cells[i]!=0;
    }
    if(wet) {
      system.gather(cells,remaining);x.assign(remaining.size(),0);
      const double tolerance=body_space_column_tolerance*std::sqrt(system.inner(remaining,remaining));
      system.solve(remaining,lz);lp=lz;double rz=system.inner(remaining,lz);int count{};
      while(std::sqrt(system.inner(remaining,remaining))>tolerance) {
        if(stop.stop_requested()){out.fluid.cancelled=true;return false;}
        if(++count>grid.settings.pressure_iterations){out.fluid.diagnostic="Boundary pressure iteration budget exhausted";return false;}
        system.apply(grid,response,lp,lq,wrench);
        const double denominator=system.inner(lp,lq);
        if(!(denominator>0)){out.fluid.diagnostic="Boundary pressure system lost positive definiteness";return false;}
        const double alpha=rz/denominator;
        for(std::size_t k=0;k<x.size();++k){x[k]+=alpha*lp[k];remaining[k]-=alpha*lq[k];}
        system.solve(remaining,lz);
        const double next=system.inner(remaining,lz),beta=next/rz;
        for(std::size_t k=0;k<x.size();++k)lp[k]=lz[k]+beta*lp[k];
        rz=next;
      }
      iterations+=count;
      std::fill(pressure.begin(),pressure.end(),0.);system.scatter(x,pressure);
      auto push=transpose(grid,pressure);
      for(auto& value:push){value.linear=mul(value.linear,-1);value.angular=-value.angular;}
      const auto added=response.apply(push);
      for(std::size_t b=0;b<motion.size();++b){motion[b].linear=add(motion[b].linear,added[b].linear);motion[b].angular+=added[b].angular;}
    }
    for(std::size_t b=0;b<n;++b)mobility[a*n+b]=component(motion[axes[b].first],axes[b].second);
  }
  // Bounded rows as dense body-axis data: a row's rate is a constant from the
  // immobile axes plus its few mobile-axis terms, and its unit impulse changes
  // every mobile axis velocity by a precomputed column.
  std::vector<int> axis_of(boundaries.bodies.size()*3,-1);
  for(std::size_t a=0;a<n;++a)axis_of[axes[a].first*3+std::size_t(axes[a].second)]=int(a);
  std::vector<double> v(n);for(std::size_t a=0;a<n;++a)v[a]=component(velocity[axes[a].first],axes[a].second);
  std::vector<std::size_t> limited,start{0};std::vector<int> entry_axis;
  std::vector<double> entry_value,change,diagonal,bias,g(n);
  for(std::size_t i=0;i<rows.size();++i)if(response.limited(i)) {
    std::fill(g.begin(),g.end(),0.);double constant=-rows[i].target;
    for(const auto& term:rows[i].terms)for(int axis=0;axis<3;++axis)if(const double value=component(term.jacobian,axis)) {
      if(const int a=axis_of[term.body*3+std::size_t(axis)];a>=0)g[std::size_t(a)]+=value;
      else constant+=value*component(velocity[term.body],axis);
    }
    const auto at=change.size();change.resize(at+n);double d=rows[i].compliance;
    for(std::size_t a=0;a<n;++a)if(g[a]!=0)for(std::size_t b=0;b<n;++b)change[at+b]+=g[a]*mobility[a*n+b];
    for(std::size_t b=0;b<n;++b)d+=g[b]*change[at+b];
    if(!(d>1e-20)){change.resize(at);continue;}
    for(std::size_t a=0;a<n;++a)if(g[a]!=0){entry_axis.push_back(int(a));entry_value.push_back(g[a]);}
    limited.push_back(i);start.push_back(entry_axis.size());diagonal.push_back(d);bias.push_back(constant);
  }
  double scale=1;for(const double value:v)scale=std::max(scale,std::abs(value));
  const double tolerance=grid.settings.pressure_tolerance*scale;
  for(int sweep=0;sweep<body_space_sweeps;++sweep) {
    double largest{};
    for(std::size_t k=0;k<limited.size();++k) {
      const auto i=limited[k];const auto& row=rows[i];
      double lower=row.unilateral?0:row.lower,upper=row.upper;
      if(row.friction_normal){upper=row.friction*std::max(0.,impulse[*row.friction_normal]);lower=-upper;}
      double residual=bias[k]+row.compliance*impulse[i];
      for(std::size_t e=start[k];e<start[k+1];++e)residual+=entry_value[e]*v[std::size_t(entry_axis[e])];
      const double next=std::clamp(impulse[i]-body_space_relaxation*residual/diagonal[k],lower,upper),delta=next-impulse[i];
      if(delta==0)continue;
      impulse[i]=next;
      const double* column=change.data()+k*n;
      for(std::size_t b=0;b<n;++b)v[b]+=column[b]*delta;
      largest=std::max(largest,std::abs(delta)*diagonal[k]);
    }
    if(largest<=tolerance)break;
  }
  response.fix(impulse);reset();
  if(!project_response(grid,boundaries,response,out,history,generation,stop))return false;
  iterations+=out.fluid.metrics.iterations;
  return true;
}
}
bool project_boundaries(Grid& grid,Boundaries& boundaries,BoundaryResult& out,std::stop_token stop) {
  BoundaryResponse response(boundaries);std::vector<double> original;
  thread_local std::uint64_t solves{};const auto generation=++solves; // one liquid system per substep
  std::vector<std::vector<double>> history;
  for(const auto& face:grid.faces)original.push_back(face.velocity);
  const auto metrics=out.fluid.metrics;
  int iterations{};
  // Contact pivots solve feasibility; Coulomb-limit feedback has its own fixed
  // budget. Many convex pieces must not consume that budget before a feasible
  // contact set exists. Both work counts remain bounded and cancellable.
  const auto pivot_budget=4*std::min<std::size_t>(boundaries.rows.size(),64)+1;
  int rounds{};
  const bool grains=grid.settings.material==core::PhysicsFluidMaterial::granular;
  const auto accept=[&] {
    out.fluid.metrics.iterations=iterations;
    for(std::size_t i=0;i<boundaries.bodies.size();++i)boundaries.bodies[i].velocity=out.fluid.integration_velocities[i];
    return true;
  };
  for(std::size_t pass=0;pass<pivot_budget+grid.settings.constraint_iterations+granular_rounds;++pass) {
    out.fluid.metrics=metrics;out.fluid.metrics.constraint_passes=pass+1;
    out.fluid.metrics.scratch_bytes+=(2*pressure_history_limit+2)*grid.cells.size()*sizeof(double);
    for(std::size_t i=0;i<original.size();++i)grid.faces[i].velocity=original[i];
    for(auto& cell:grid.cells)cell.gauge=false;
    if(!project_response(grid,boundaries,response,out,history,generation,stop))return false;
    iterations+=out.fluid.metrics.iterations;
    if(response.refine(out.impulses,grid.settings.pressure_tolerance)) {
      // Friction updates run only once the contact set is feasible, so the last
      // solve already holds every normal contact; only its Coulomb limits lag by
      // one update. A body resting in liquid can keep that coupled feedback
      // drifting; shorter steps do not settle it, so keep the solved iterate.
      if(response.friction_updates()>std::size_t(grid.settings.constraint_iterations))return accept();
      // Granular active sets change the liquid itself and keep pivoting.
      if(pass+1>=body_space_after&&!response.mobility_axes().empty()&&!grains&&!grid.settings.packing)
        return solve_body_space(grid,boundaries,response,out,history,generation,original,iterations,stop)&&accept();
      continue;
    }
    if(granular_active_set(grid,out,rounds))continue;
    return accept();
  }
  out.fluid.diagnostic="Collider contact/friction active-set budget exhausted (passes "+
      std::to_string(out.fluid.metrics.constraint_passes)+", friction updates "+std::to_string(response.friction_updates())+")";
  out.fluid.retry_shorter=true;return false;
}
} // namespace vecto::physics::flip
