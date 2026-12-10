#include "flip_fluid_boundaries.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace vecto::physics::flip {
namespace {
double product(response::Motion a,response::Motion b) {
  return a.linear.x*b.linear.x+a.linear.y*b.linear.y+a.angular*b.angular;
}
void accumulate(response::Motion& a,response::Motion b,double scale) {
  a.linear.x+=b.linear.x*scale;a.linear.y+=b.linear.y*scale;a.angular+=b.angular*scale;
}
response::Motion inverse(const BoundaryBody& body,response::Motion value) {
  return {{value.linear.x*body.inverse_mass,value.linear.y*body.inverse_mass},value.angular*body.inverse_inertia};
}
double rate(const BoundaryRow& row,std::span<const response::Motion> velocities) {
  double value=0;for(const auto& term:row.terms)value+=product(term.jacobian,velocities[term.body]);return value;
}
double inner(const std::vector<double>& a,const std::vector<double>& b) {
  return std::inner_product(a.begin(),a.end(),b.begin(),0.);
}
}
BoundaryResponse::BoundaryResponse(const Boundaries& input):input_(input) {
  state_.resize(input.rows.size());fixed_.resize(input.rows.size());
  // Speculative and separated contacts start inactive. Treating every candidate
  // normal as an equality makes their different gap targets inconsistent and
  // creates enormous cancelling impulses before the first feasibility pivot.
  for(std::size_t i=0;i<input.rows.size();++i)
    if(input.rows[i].unilateral||input.rows[i].friction_normal)state_[i]=-1;
  for(const auto& row:input.rows) {
    double diagonal=row.compliance;
    for(const auto& term:row.terms)diagonal+=product(term.jacobian,inverse(input.bodies[term.body],term.jacobian));
    diagonal_.push_back(std::max(diagonal,1e-20));
  }
  for(std::size_t i=0;i<input.bodies.size();++i) {
    if(input.bodies[i].inverse_mass>0){mobility_axes_.emplace_back(i,0);mobility_axes_.emplace_back(i,1);}
    if(input.bodies[i].inverse_inertia>0)mobility_axes_.emplace_back(i,2);
    if(mobility_axes_.size()>max_cached_response_dofs){mobility_axes_.clear();break;}
  }
}
std::vector<response::Motion> BoundaryResponse::solve(std::vector<response::Motion> velocity,std::vector<double> rhs,std::vector<double>* reactions) const {
  if(rhs.empty())return velocity;
  for(std::size_t i=0;i<rhs.size();++i)if(state_[i])rhs[i]=0;
  // A sparse Schur solve avoids a dense per-world matrix. The tiny diagonal
  // regularizer only selects a unique impulse for redundant material rows.
  std::vector<double> x(rhs.size()),r=rhs,z(rhs.size()),p(rhs.size()),q(rhs.size());
  // Contact-limit feedback needs a more accurate inner response than the fluid
  // tolerance, especially when several curved pieces share a normal reaction.
  const double tolerance=std::max(1e-14,std::sqrt(inner(rhs,rhs))*1e-12);
  for(std::size_t i=0;i<r.size();++i)z[i]=r[i]/diagonal_[i];p=z;
  double rz=inner(r,z);
  std::vector<response::Motion> work(input_.bodies.size());
  for(int iteration=0;iteration<256&&std::sqrt(inner(r,r))>tolerance;++iteration) {
    std::fill(work.begin(),work.end(),response::Motion{});
    for(std::size_t i=0;i<p.size();++i)for(const auto& term:input_.rows[i].terms)
      accumulate(work[term.body],term.jacobian,p[i]);
    for(std::size_t i=0;i<work.size();++i)work[i]=inverse(input_.bodies[i],work[i]);
    for(std::size_t i=0;i<p.size();++i)q[i]=state_[i]?p[i]:rate(input_.rows[i],work)+(input_.rows[i].compliance+diagonal_[i]*1e-12)*p[i];
    const double denominator=inner(p,q);if(!(denominator>0))break;
    const double alpha=rz/denominator;
    for(std::size_t i=0;i<p.size();++i){x[i]+=alpha*p[i];r[i]-=alpha*q[i];z[i]=r[i]/diagonal_[i];}
    const double next=inner(r,z),beta=next/rz;
    for(std::size_t i=0;i<p.size();++i)p[i]=z[i]+beta*p[i];rz=next;
  }
  if(std::sqrt(inner(r,r))>tolerance*10)throw std::runtime_error("FLIP: boundary constraint response did not converge");
  for(std::size_t i=0;i<x.size();++i)for(const auto& term:input_.rows[i].terms)
    accumulate(velocity[term.body],inverse(input_.bodies[term.body],term.jacobian),x[i]);
  if(reactions){*reactions=std::move(x);for(std::size_t i=0;i<reactions->size();++i)if(state_[i])(*reactions)[i]=fixed_[i];}
  return velocity;
}
void BoundaryResponse::add_fixed(std::vector<response::Motion>& velocity) const {
  for(std::size_t i=0;i<state_.size();++i)if(state_[i])for(const auto& term:input_.rows[i].terms)
    accumulate(velocity[term.body],inverse(input_.bodies[term.body],term.jacobian),fixed_[i]);
}
void BoundaryResponse::accelerate_bounds(const std::vector<double>& previous) {
  // With an unchanged contact set, Coulomb limits and the pressure response form
  // a coupled affine fixed point. Plain limit replacement can converge far more
  // slowly than the active-set budget. A bounded three-history Anderson step
  // solves that feedback without changing the contact law or pressure tolerance.
  // Histories never cross a stick/slip or contact activation change.
  std::vector<double> residual(fixed_.size());
  for(std::size_t i=0;i<residual.size();++i)residual[i]=fixed_[i]-previous[i];
  std::array<std::vector<double>,3> basis;
  std::array<std::array<double,3>,3> upper{};
  std::array<double,3> coefficients{};
  std::array<std::size_t,3> history{};std::size_t rank{};
  const double threshold=1e-12*std::max(1.,std::sqrt(inner(residual,residual)));
  for(std::size_t h=0;h<bound_history_;++h) {
    auto column=residual;
    for(std::size_t i=0;i<column.size();++i)column[i]-=bound_residuals_[h][i];
    for(int pass=0;pass<2;++pass)for(std::size_t j=0;j<rank;++j) {
      const double projection=inner(column,basis[j]);upper[j][rank]+=projection;
      for(std::size_t i=0;i<column.size();++i)column[i]-=projection*basis[j][i];
    }
    const double norm=std::sqrt(inner(column,column));
    if(norm<=threshold){for(std::size_t j=0;j<rank;++j)upper[j][rank]=0;continue;}
    upper[rank][rank]=norm;for(auto& value:column)value/=norm;
    coefficients[rank]=inner(column,residual);basis[rank]=std::move(column);history[rank++]=h;
  }
  for(std::size_t n=rank;n-->0;) {
    for(std::size_t j=n+1;j<rank;++j)coefficients[n]-=upper[n][j]*coefficients[j];
    coefficients[n]/=upper[n][n];
  }
  auto candidate=fixed_;bool valid=true;
  for(std::size_t i=0;i<candidate.size();++i)if(input_.rows[i].friction_normal&&state_[i]) {
    for(std::size_t j=0;j<rank;++j) {
      const auto h=history[j];
      candidate[i]-=coefficients[j]*(previous[i]-bound_points_[h][i]+residual[i]-bound_residuals_[h][i]);
    }
    valid&=std::isfinite(candidate[i])&&state_[i]*candidate[i]>=0;
  }
  if(valid)fixed_=std::move(candidate);
  else bound_history_=0;
  if(bound_history_==bound_points_.size()) {
    std::rotate(bound_points_.begin(),bound_points_.begin()+1,bound_points_.end());
    std::rotate(bound_residuals_.begin(),bound_residuals_.begin()+1,bound_residuals_.end());
    --bound_history_;
  }
  bound_points_[bound_history_]=previous;bound_residuals_[bound_history_++]=std::move(residual);
}
std::vector<response::Motion> BoundaryResponse::apply(std::span<const response::Motion> impulses) const {
  if(mobility_axes_.empty())return apply_uncached(impulses);
  const auto component=[](const response::Motion& value,int axis){return axis==0?value.linear.x:axis==1?value.linear.y:value.angular;};
  const auto set=[](response::Motion& value,int axis,double number){if(axis==0)value.linear.x=number;else if(axis==1)value.linear.y=number;else value.angular=number;};
  const auto count=mobility_axes_.size();
  if(mobility_.empty()||mobility_state_!=state_) {
    // The pressure operator must be linear throughout PCG. Reusing a bounded
    // response matrix also avoids solving the same small collider system for
    // every grid iteration. Larger islands retain the sparse response path.
    mobility_.resize(count*count);std::vector<response::Motion> unit(input_.bodies.size());
    for(std::size_t column=0;column<count;++column) {
      const auto [body,axis]=mobility_axes_[column];set(unit[body],axis,1);
      const auto motion=apply_uncached(unit);set(unit[body],axis,0);
      for(std::size_t row=0;row<count;++row) {
        const auto [owner,direction]=mobility_axes_[row];mobility_[row*count+column]=component(motion[owner],direction);
      }
    }
    for(std::size_t row=0;row<count;++row)for(std::size_t column=0;column<row;++column) {
      const double value=(mobility_[row*count+column]+mobility_[column*count+row])*.5;
      mobility_[row*count+column]=mobility_[column*count+row]=value;
    }
    mobility_state_=state_;
  }
  std::vector<response::Motion> velocity(input_.bodies.size());
  for(std::size_t row=0;row<count;++row) {
    double value{};
    for(std::size_t column=0;column<count;++column) {
      const auto [body,axis]=mobility_axes_[column];value+=mobility_[row*count+column]*component(impulses[body],axis);
    }
    const auto [body,axis]=mobility_axes_[row];set(velocity[body],axis,value);
  }
  return velocity;
}
std::vector<response::Motion> BoundaryResponse::apply_uncached(std::span<const response::Motion> impulses) const {
  std::vector<response::Motion> velocity(input_.bodies.size());
  for(std::size_t i=0;i<velocity.size();++i)velocity[i]=inverse(input_.bodies[i],impulses[i]);
  std::vector<double> rhs(input_.rows.size());
  for(std::size_t i=0;i<rhs.size();++i)rhs[i]=-rate(input_.rows[i],velocity);
  return solve(std::move(velocity),std::move(rhs));
}
std::vector<response::Motion> BoundaryResponse::baseline() const {
  std::vector<response::Motion> velocity;for(const auto& body:input_.bodies)velocity.push_back(body.velocity);
  add_fixed(velocity);
  std::vector<double> rhs(input_.rows.size());
  for(std::size_t i=0;i<rhs.size();++i)rhs[i]=input_.rows[i].target-rate(input_.rows[i],velocity);
  return solve(std::move(velocity),std::move(rhs));
}
bool BoundaryResponse::limited(std::size_t i) const {
  const auto& row=input_.rows[i];
  return row.unilateral||row.friction_normal||std::isfinite(row.lower)||std::isfinite(row.upper);
}
void BoundaryResponse::fix(std::span<const double> impulses) {
  for(std::size_t i=0;i<state_.size();++i)if(limited(i)){state_[i]=1;fixed_[i]=impulses[i];}
  bound_history_=0;
}
bool BoundaryResponse::refine(std::span<const response::Motion> pressure,double tolerance) {
  if(input_.rows.empty())return false;
  std::vector<response::Motion> velocity;for(std::size_t i=0;i<input_.bodies.size();++i) {
    auto value=input_.bodies[i].velocity;accumulate(value,inverse(input_.bodies[i],pressure[i]),1);velocity.push_back(value);
  }
  add_fixed(velocity);std::vector<double> rhs(input_.rows.size()),reaction;
  for(std::size_t i=0;i<rhs.size();++i)rhs[i]=input_.rows[i].target-rate(input_.rows[i],velocity);
  velocity=solve(std::move(velocity),std::move(rhs),&reaction);
  // Contact feasibility must include the fluid's added inertia. Pivot against
  // this coupled reaction, rather than solving a separate rigid-only contact
  // problem or simultaneously clamping contradictory unconstrained impulses.
  if(!contacts_initialized_) {
    feasible_=reaction;lower_.resize(reaction.size());upper_.resize(reaction.size());
    for(std::size_t i=0;i<reaction.size();++i) {
      const auto& row=input_.rows[i];lower_[i]=row.unilateral?0:row.lower;upper_[i]=row.upper;
      if(row.friction_normal) {
        upper_[i]=row.friction*std::max(0.,reaction[*row.friction_normal]);lower_[i]=-upper_[i];
        const double speed=rate(row,velocity)-row.target;
        if(std::abs(speed)>tolerance)feasible_[i]=speed>0?lower_[i]:upper_[i];
      }
      feasible_[i]=std::clamp(feasible_[i],lower_[i],upper_[i]);
      state_[i]=feasible_[i]==lower_[i]?-1:feasible_[i]==upper_[i]?1:0;
      fixed_[i]=state_[i]?feasible_[i]:0;
    }
    contacts_initialized_=true;return true;
  }
  double fraction=1;std::optional<std::size_t> blocking;int side{};
  for(std::size_t i=0;i<reaction.size();++i)if(!state_[i]) {
    const double delta=reaction[i]-feasible_[i],epsilon=tolerance*(1+std::abs(feasible_[i]));
    double candidate=1;int bound{};
    if(delta>0&&reaction[i]>upper_[i]+epsilon){candidate=(upper_[i]-feasible_[i])/delta;bound=1;}
    if(delta<0&&reaction[i]<lower_[i]-epsilon){candidate=(lower_[i]-feasible_[i])/delta;bound=-1;}
    if(bound&&candidate<fraction){fraction=std::clamp(candidate,0.,1.);blocking=i;side=bound;}
  }
  for(std::size_t i=0;i<feasible_.size();++i)feasible_[i]+=fraction*(reaction[i]-feasible_[i]);
  if(blocking) {
    const auto i=*blocking;state_[i]=side;fixed_[i]=feasible_[i]=side<0?lower_[i]:upper_[i];
    bound_history_=0;return true;
  }
  for(std::size_t i=0;i<state_.size();++i)if(state_[i]&&lower_[i]!=upper_[i]) {
    const auto& row=input_.rows[i];const double speed=rate(row,velocity);
    const double gradient=speed-row.target+(row.compliance+diagonal_[i]*1e-12)*reaction[i];
    const double epsilon=tolerance*std::max({1.,std::abs(speed),std::abs(row.target)});
    if((state_[i]<0&&gradient<-epsilon)||(state_[i]>0&&gradient>epsilon)) {
      state_[i]=0;fixed_[i]=0;bound_history_=0;return true;
    }
  }
  const auto previous=fixed_;const auto previous_state=state_;
  for(std::size_t i=0;i<reaction.size();++i)if(const auto normal=input_.rows[i].friction_normal) {
    const double cap=input_.rows[i].friction*std::max(0.,reaction[*normal]);
    lower_[i]=-cap;upper_[i]=cap;
    if(state_[i])fixed_[i]=state_[i]*cap;
    else if(std::abs(reaction[i])>cap+tolerance*(1+std::abs(reaction[i]))) {
      state_[i]=reaction[i]<0?-1:1;fixed_[i]=state_[i]*cap;
    }
  }
  bool changed=state_!=previous_state;
  for(std::size_t i=0;i<fixed_.size();++i)changed|=std::abs(fixed_[i]-previous[i])>tolerance*(1+std::abs(fixed_[i]));
  if(state_!=previous_state)bound_history_=0;
  else if(changed)accelerate_bounds(previous);
  if(changed) {
    ++friction_updates_;
    for(std::size_t i=0;i<state_.size();++i) {
      if(input_.rows[i].friction_normal&&state_[i]){upper_[i]=std::abs(fixed_[i]);lower_[i]=-upper_[i];}
      feasible_[i]=state_[i]?fixed_[i]:std::clamp(reaction[i],lower_[i],upper_[i]);
    }
  }
  return changed;
}
} // namespace vecto::physics::flip
