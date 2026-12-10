#pragma once

#include "flip_fluid_internal.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vecto::physics::flip {
// Compact matrix-free pressure operator over the unknown (active, non-gauge)
// cells, stored in local order (ascending cell index). Rows are precomputed once
// per solve, so Krylov loops run over dense arrays instead of the whole grid,
// and only wet boundary cells visit the low-rank rigid response. Reused per
// thread: these arrays exceed the allocator's mmap threshold and would
// otherwise be faulted in again on every contact pass.
struct PressureSystem {
  std::vector<int> unknown,local,wet; // local -> cell, cell -> local (or -1), wet local rows
  std::vector<std::array<int,4>> neighbor; // local indices, -1 when not an unknown
  std::vector<std::array<double,4>> weight;
  std::vector<double> laplacian,precondition;

  void build(const Grid& grid,const std::vector<double>& diagonal,const BoundaryResponse& response,std::size_t bodies,
             std::uint64_t generation) {
    // Contact passes of one substep change only the constrained body response,
    // not the liquid: keep the factorization and refresh the small coupling.
    if(generation==generation_&&coupled_&&same_unknowns(grid)&&couple_response(response,bodies)){factor_small();return;}
    generation_=generation;
    const auto count=grid.cells.size();unknown.clear();wet.clear();local.assign(count,-1);
    const auto solved=[&](int i){return i>=0&&grid.cells[i].active&&!grid.cells[i].gauge;};
    for(std::size_t i=0;i<count;++i)if(solved(int(i))){local[i]=int(unknown.size());unknown.push_back(int(i));}
    const auto n=unknown.size();
    neighbor.assign(n,{-1,-1,-1,-1});weight.assign(n,{});laplacian.assign(n,0);precondition.assign(n,0);
    for(std::size_t k=0;k<n;++k) {
      const auto& cell=grid.cells[unknown[k]];
      if(!cell.boundary.empty())wet.push_back(int(k));
      for(int side=0;side<4;++side) {
        const auto& f=grid.faces[cell.faces[side]];
        if(!(f.mass>0&&f.open>1e-12))continue;
        const double w=f.open*f.open/f.mass;laplacian[k]+=w;
        const int other=f.negative==unknown[k]?f.positive:f.negative;
        if(solved(other)){neighbor[k][side]=local[other];weight[k][side]=w;}
      }
    }
    coupled_=couple_columns(grid,bodies)&&couple_response(response,bodies);
    // Modified incomplete Cholesky, MIC(0), in natural cell order. It changes
    // only the Krylov path; the residual test enforces the same tolerance.
    // With the exact rigid term below, it factors only the liquid Laplacian.
    constexpr double tau=.97,sigma=.25;
    for(std::size_t k=0;k<n;++k) {
      const double a=coupled_&&laplacian[k]>0?laplacian[k]:diagonal[unknown[k]];double e=a;
      for(int s=0;s<4;++s)if(const int j=neighbor[k][s];j>=0&&j<int(k)) {
        const double p=precondition[j],w=weight[k][s];e-=w*w*p*p;
        for(int m=0;m<4;++m)if(const int o=neighbor[j][m];o>j&&o!=int(k))e-=tau*w*weight[j][m]*p*p;
      }
      if(e<sigma*a)e=a;
      precondition[k]=1/std::sqrt(e);
    }
    if(coupled_){solve_columns();factor_small();}
  }
  bool same_unknowns(const Grid& grid) const {
    std::size_t at=0;
    for(std::size_t i=0;i<grid.cells.size();++i)if(grid.cells[i].active&&!grid.cells[i].gauge)
      if(at>=unknown.size()||unknown[at++]!=int(i))return false;
    return at==unknown.size();
  }
  // Local vector views of cell-indexed values; the solver never reads other cells.
  void gather(const std::vector<double>& cells,std::vector<double>& values) const {
    values.resize(unknown.size());for(std::size_t k=0;k<unknown.size();++k)values[k]=cells[unknown[k]];
  }
  void scatter(const std::vector<double>& values,std::vector<double>& cells) const {
    for(std::size_t k=0;k<unknown.size();++k)cells[unknown[k]]=values[k];
  }
  static double inner(const std::vector<double>& a,const std::vector<double>& b) {
    double sum{};for(std::size_t k=0;k<a.size();++k)sum+=a[k]*b[k];return sum;
  }
  // product = A value over local rows: Laplacian plus the exact rigid coupling.
  void apply(const Grid& grid,const BoundaryResponse& response,const std::vector<double>& value,
             std::vector<double>& product,std::vector<response::Motion>& wrench) const {
    std::fill(wrench.begin(),wrench.end(),response::Motion{});
    for(const int k:wet)for(const auto& term:grid.cells[unknown[k]].boundary) {
      auto& w=wrench[term.body];w.linear=add(w.linear,mul(term.jacobian.linear,value[k]));w.angular+=term.jacobian.angular*value[k];
    }
    product.resize(unknown.size());
    for(std::size_t k=0;k<unknown.size();++k) {
      double sum=laplacian[k]*value[k];
      for(int s=0;s<4;++s)if(const int j=neighbor[k][s];j>=0)sum-=weight[k][s]*value[j];
      product[k]=sum;
    }
    const auto motion=response.apply(wrench);
    for(const int k:wet) {
      double rate{};
      for(const auto& term:grid.cells[unknown[k]].boundary) {
        const auto& v=motion[term.body];rate+=dot(term.jacobian.linear,v.linear)+term.jacobian.angular*v.angular;
      }
      product[k]+=rate;
    }
  }
  // Woodbury form of the low-rank rigid coupling U C U^T. U holds the wet
  // cells' Jacobian columns for each touched body DOF and C is the constrained
  // body response, so the preconditioner sees the added-mass term exactly:
  // (M + U C U^T)^-1 = M^-1 - M^-1 U (I + C U^T M^-1 U)^-1 C U^T M^-1.
  static constexpr std::size_t max_coupled_dofs=24;
  std::uint64_t generation_{};
  bool coupled_{};
  std::vector<std::size_t> dofs;
  std::vector<std::vector<double>> columns,solved;
  std::vector<double> response_matrix,gram,lu;
  std::vector<std::size_t> pivots;
  static double component(const response::Motion& m,std::size_t c){return c==0?m.linear.x:c==1?m.linear.y:m.angular;}
  bool couple_columns(const Grid& grid,std::size_t bodies) {
    dofs.clear();
    std::vector<int> slot(bodies*3,-1);
    for(const int k:wet)for(const auto& term:grid.cells[unknown[k]].boundary)for(std::size_t c=0;c<3;++c)
      if(component(term.jacobian,c)!=0&&slot[term.body*3+c]<0){slot[term.body*3+c]=int(dofs.size());dofs.push_back(term.body*3+c);}
    const auto k=dofs.size();
    if(!k||k>max_coupled_dofs){dofs.clear();return false;}
    columns.resize(k);solved.resize(k);
    for(auto& column:columns)column.assign(unknown.size(),0);
    for(const int row:wet)for(const auto& term:grid.cells[unknown[row]].boundary)for(std::size_t c=0;c<3;++c)
      if(const int s=slot[term.body*3+c];s>=0)columns[s][row]+=component(term.jacobian,c);
    return true;
  }
  bool couple_response(const BoundaryResponse& response,std::size_t bodies) {
    const auto k=dofs.size();if(!k)return false;
    response_matrix.assign(k*k,0);
    std::vector<response::Motion> unit(bodies);
    for(std::size_t a=0;a<k;++a) {
      std::fill(unit.begin(),unit.end(),response::Motion{});
      auto& m=unit[dofs[a]/3];(dofs[a]%3==0?m.linear.x:dofs[a]%3==1?m.linear.y:m.angular)=1;
      const auto motion=response.apply(unit);
      for(std::size_t b=0;b<k;++b)response_matrix[b*k+a]=component(motion[dofs[b]/3],dofs[b]%3);
    }
    for(std::size_t a=0;a<k;++a)for(std::size_t b=0;b<a;++b)
      response_matrix[a*k+b]=response_matrix[b*k+a]=.5*(response_matrix[a*k+b]+response_matrix[b*k+a]);
    for(std::size_t a=0;a<k;++a)if(!(response_matrix[a*k+a]>=0)){dofs.clear();return false;}
    return true;
  }
  void solve_columns() {
    const auto k=dofs.size();gram.assign(k*k,0);
    for(std::size_t a=0;a<k;++a){solved[a].assign(unknown.size(),0);mic(columns[a],solved[a]);}
    for(std::size_t a=0;a<k;++a)for(std::size_t b=0;b<k;++b) {
      double sum{};for(const int row:wet)sum+=columns[a][row]*solved[b][row];gram[a*k+b]=sum;
    }
  }
  void factor_small() {
    const auto k=dofs.size();
    lu.assign(k*k,0);pivots.resize(k);
    for(std::size_t a=0;a<k;++a)for(std::size_t b=0;b<k;++b) {
      double sum=a==b?1.:0.;for(std::size_t c=0;c<k;++c)sum+=response_matrix[a*k+c]*gram[c*k+b];lu[a*k+b]=sum;
    }
    for(std::size_t c=0;c<k;++c) {
      std::size_t best=c;for(std::size_t r=c+1;r<k;++r)if(std::abs(lu[r*k+c])>std::abs(lu[best*k+c]))best=r;
      pivots[c]=best;if(best!=c)for(std::size_t j=0;j<k;++j)std::swap(lu[c*k+j],lu[best*k+j]);
      if(std::abs(lu[c*k+c])<1e-300){dofs.clear();return;}
      for(std::size_t r=c+1;r<k;++r) {
        const double f=lu[r*k+c]/=lu[c*k+c];
        for(std::size_t j=c+1;j<k;++j)lu[r*k+j]-=f*lu[c*k+j];
      }
    }
  }
  void solve(const std::vector<double>& r,std::vector<double>& z) const {
    z.resize(unknown.size());mic(r,z);
    const auto k=dofs.size();if(!k)return;
    std::array<double,max_coupled_dofs> y{},t{};
    for(std::size_t a=0;a<k;++a){double sum{};for(const int row:wet)sum+=columns[a][row]*z[row];y[a]=sum;}
    for(std::size_t a=0;a<k;++a){double sum{};for(std::size_t b=0;b<k;++b)sum+=response_matrix[a*k+b]*y[b];t[a]=sum;}
    for(std::size_t c=0;c<k;++c)std::swap(t[c],t[pivots[c]]);
    for(std::size_t c=0;c<k;++c)for(std::size_t r=c+1;r<k;++r)t[r]-=lu[r*k+c]*t[c];
    for(std::size_t c=k;c-->0;){for(std::size_t j=c+1;j<k;++j)t[c]-=lu[c*k+j]*t[j];t[c]/=lu[c*k+c];}
    for(std::size_t row=0;row<unknown.size();++row){double sum{};for(std::size_t a=0;a<k;++a)sum+=solved[a][row]*t[a];z[row]-=sum;}
  }
  void mic(const std::vector<double>& r,std::vector<double>& z) const {
    const auto n=unknown.size();
    for(std::size_t k=0;k<n;++k) {
      double t=r[k];
      for(int s=0;s<4;++s)if(const int j=neighbor[k][s];j>=0&&j<int(k))t+=weight[k][s]*precondition[j]*z[j];
      z[k]=t*precondition[k];
    }
    for(std::size_t k=n;k-->0;) {
      double t=z[k];
      for(int s=0;s<4;++s)if(const int j=neighbor[k][s];j>int(k))t+=weight[k][s]*precondition[k]*z[j];
      z[k]=t*precondition[k];
    }
  }
};
} // namespace vecto::physics::flip
