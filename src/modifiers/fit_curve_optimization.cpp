#include "vecto/platform/environment.hpp"
#include "fit_curve_envelope.hpp"
#include "fit_curve_merit.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

namespace vecto::core::fit_detail {
namespace {
using namespace optimization;
constexpr unsigned bandwidth=2*(3*width+3)+1;
using Axis=std::array<double,width>;
std::pair<Axis,Axis> spline_basis(double t) {
  constexpr auto knots=[] {
    std::array<double,width+4> result{};
    for(unsigned i=4;i<result.size();++i)result[i]=i>=width?1:static_cast<double>(i-3)/correction_spans;
    return result;
  }();
  std::array<double,width+3> current{},quadratic{};
  for(unsigned i=0;i<current.size();++i)
    current[i]=(t>=knots[i]&&(t<knots[i+1]||(t==1&&knots[i+1]==1&&knots[i]<1)))?1:0;
  for(unsigned degree=1;degree<=3;++degree) {
    auto next=current;
    for(unsigned i=0;i<width+3-degree;++i) {
      next[i]=0;
      if(knots[i+degree]>knots[i])next[i]+=(t-knots[i])*current[i]/(knots[i+degree]-knots[i]);
      if(knots[i+degree+1]>knots[i+1])next[i]+=(knots[i+degree+1]-t)*current[i+1]/(knots[i+degree+1]-knots[i+1]);
    }
    current=next;if(degree==2)quadratic=current;
  }
  Axis value{},derivative{};
  for(unsigned i=0;i<width;++i) {
    value[i]=current[i];
    if(knots[i+3]>knots[i])derivative[i]+=3*quadratic[i]/(knots[i+3]-knots[i]);
    if(knots[i+4]>knots[i+1])derivative[i]-=3*quadratic[i+1]/(knots[i+4]-knots[i+1]);
  }
  return {value,derivative};
}
std::pair<Axis,Axis> basis(double t) {
  auto [value,derivative]=spline_basis(t);const double s=1-t;
  for(unsigned i=0;i<width;++i) {
    derivative[i]=4*(value[i]*(1-2*t)+derivative[i]*t*s);value[i]*=4*t*s;
  }
  return {value,derivative};
}
Sample sample(const Envelope& envelope,double u,double v,const SurfacePatch* originating_patch=nullptr) {
  const auto& patch=originating_patch?*originating_patch:envelope.patches[envelope.patch_at(u,v)];
  const auto value=patch.sample_in_frame(u,v);
  const auto [bu,du]=basis(u);const auto [bv,dv]=basis(v);
  const double frame_scale=length(patch.derivative_tangent);
  Sample result;result.frame=mul(patch.derivative_tangent,1/frame_scale);
  result.du=mul(value.du,frame_scale/envelope.prepared->scale);result.dv=mul(value.dv,frame_scale/envelope.prepared->scale);
  result.position={u,v};result.radius=std::min(u,1-u)+std::min(v,1-v);
  result.denominator=result.radius;
  for(unsigned y=0;y<width;++y)for(unsigned x=0;x<width;++x) {
    const auto i=y*width+x;result.u[i]=du[x]*bv[y];result.v[i]=bu[x]*dv[y];
    if(result.u[i]!=0||result.v[i]!=0)result.indices[result.size++]=i;
  }
  return result;
}
Point into_frame(const Sample& s,Point p) { return {dot(s.frame,p),cross(s.frame,p)}; }
Point from_frame(const Sample& s,Point p) {
  return {s.frame.x*p.x-s.frame.y*p.y,s.frame.y*p.x+s.frame.x*p.y};
}
std::pair<Point,Point> derivatives(const Sample& s,const Coefficients& coefficients) {
  auto du=s.du,dv=s.dv;
  for(unsigned k=0;k<s.size;++k) {
    const auto i=s.indices[k];const auto c=into_frame(s,coefficients[i]);
    du=add(du,mul(c,s.u[i]));dv=add(dv,mul(c,s.v[i]));
  }
  return {du,dv};
}
double preservation_at(const std::array<double,16>& values,double u,double v) {
  const auto b=[](double t) {const double s=1-t;return std::array<double,4>{s*s*s,3*t*s*s,3*t*t*s,t*t*t};};
  const auto x=b(u),y=b(v);double result{};
  for(unsigned j=0;j<4;++j)for(unsigned i=0;i<4;++i)result+=values[j*4+i]*x[i]*y[j]*.01;
  return result;
}
double deficit(const Sample& s,Point du,Point dv) {
  return (s.minimum-cross(du,dv))/s.denominator;
}
double deficit(const Sample& s,const Coefficients& coefficients) {
  if(s.affine_axis)return s.minimum-s.affine_intercept-dot(s.affine_gradient,coefficients[s.indices[0]]);
  const auto [du,dv]=derivatives(s,coefficients);return deficit(s,du,dv);
}
enum class ConstraintInsert { duplicate, added, full };
ConstraintInsert add_constraint(Problem& problem,const Sample& value) {
  for(auto& old:problem.orientation)
    if(old.position==value.position&&old.frame==value.frame&&old.du==value.du&&old.dv==value.dv&&
       old.affine_axis==value.affine_axis&&old.affine_gradient==value.affine_gradient&&
       old.affine_intercept==value.affine_intercept) {
      old.minimum=std::max(old.minimum,value.minimum);return ConstraintInsert::duplicate;
    }
  if(problem.orientation.size()==8192)return ConstraintInsert::full;
  problem.orientation.push_back(value);return ConstraintInsert::added;
}
bool add_corner_limits(Problem& problem,const Envelope& envelope) {
  using WidePoint=std::array<long double,2>;
  const auto determinant=[](WidePoint a,WidePoint b) {return a[0]*b[1]-a[1]*b[0];};
  for(unsigned corner=0;corner<4;++corner) {
    const bool right=corner==1||corner==2,bottom=corner>=2;
    const double u=right?1.:0.,v=bottom?1.:0.;
    const auto& patch=envelope.patches[envelope.patch_at(u,v)];
    if(!(patch.smooth_corners&(1U<<corner)))continue;
    const unsigned n=patch.degree,iu=(bottom?n:0)*n+(right?n-1:0),
        iv=(bottom?n-1:0)*(n+1)+(right?n:0);
    const auto stored_u=patch.du_controls[iu],stored_v=patch.dv_controls[iv];
    // Only analytically parallel, explicitly framed corner jets have J(0)=0.
    // A positive corner Jacobian must not acquire derivative-limit constraints.
    if(stored_u.y!=0||stored_v.y!=0)continue;
    const double frame_scale=length(patch.derivative_tangent);
    const long double scale=static_cast<long double>(frame_scale)/envelope.prepared->scale;
    const auto wide=[&](Point p)->WidePoint {return {p.x*scale,p.y*scale};};
    const auto inward=[&](Point p,Point next,unsigned degree,double span)->WidePoint {
      const long double factor=scale*degree/span;
      return {(static_cast<long double>(next.x)-p.x)*factor,
          (static_cast<long double>(next.y)-p.y)*factor};
    };
    const auto U=wide(stored_u),V=wide(stored_v);
    const auto uu=inward(stored_u,patch.du_controls[right?iu-1:iu+1],n-1,patch.u1-patch.u0);
    const auto uv=inward(stored_u,patch.du_controls[bottom?iu-n:iu+n],n,patch.v1-patch.v0);
    const auto vu=inward(stored_v,patch.dv_controls[right?iv-1:iv+1],n,patch.u1-patch.u0);
    const auto vv=inward(stored_v,patch.dv_controls[bottom?iv-n-1:iv+n+1],n-1,patch.v1-patch.v0);
    const double sign_u=right?-1.:1.,sign_v=bottom?-1.:1.;
    for(unsigned axis=0;axis<2;++axis) {
      Sample s;s.position={u,v};s.frame=mul(patch.derivative_tangent,1/frame_scale);
      s.du={static_cast<double>(U[0]),static_cast<double>(U[1])};
      s.dv={static_cast<double>(V[0]),static_cast<double>(V[1])};
      s.affine_axis=axis+1;s.size=1;s.indices[0]=(bottom?width-1:0)*width+(right?width-1:0);
      s.affine_intercept=static_cast<double>(axis==0?determinant(uu,V)+determinant(U,vu):
          determinant(uv,V)+determinant(U,vv));
      s.affine_gradient=from_frame(s,axis==0?Point{-16*sign_v*s.du.y,16*sign_v*s.du.x}:
          Point{16*sign_u*s.dv.y,-16*sign_u*s.dv.x});
      s.minimum=problem.clearance;s.denominator=1;
      if(!std::isfinite(s.affine_intercept)||!std::isfinite(s.affine_gradient.x)||
         !std::isfinite(s.affine_gradient.y)||add_constraint(problem,s)==ConstraintInsert::full)return false;
    }
  }
  return true;
}
std::array<double,4> shape_residual(Point du,Point dv,const Problem& problem) {
  du=mul(du,problem.sx);dv=mul(dv,problem.sy);
  const double a=du.x+dv.y,b=du.y-dv.x,norm=std::sqrt(a*a+b*b);
  const double c=norm>1e-20?a/norm:1,s=norm>1e-20?b/norm:0;
  return {du.x-c,du.y-s,dv.x+s,dv.y-c};
}
double energy(const Problem& problem,const Coefficients& coefficients) {
  double result{};for(const auto p:coefficients)result+=regularization*dot(p,p);
  for(const auto& s:problem.orientation) {
    const double h=deficit(s,coefficients);
    const double shifted=std::max(0.,s.multiplier+problem.penalty*h);
    result+=shifted>0?s.multiplier*h+.5*problem.penalty*h*h:
        -.5*s.multiplier*s.multiplier/problem.penalty;
  }
  for(const auto& s:problem.shape) {
    const auto [du,dv]=derivatives(s,coefficients);const auto r=shape_residual(du,dv,problem);
    for(const double value:r)result+=s.weight*value*value;
  }
  return result;
}
double objective_norm(const Problem& problem,const Coefficients& coefficients) {
  double result{};const double regularization_scale=std::sqrt(regularization);
  for(const auto p:coefficients)result=std::hypot(result,regularization_scale*p.x,regularization_scale*p.y);
  for(const auto& s:problem.shape) {
    const auto [du,dv]=derivatives(s,coefficients);const auto r=shape_residual(du,dv,problem);
    const double weight=std::sqrt(s.weight);
    for(const double value:r)result=std::hypot(result,weight*value);
  }
  return result;
}
void add_row(Matrix& matrix,Vector& rhs,const Sample& s,const Vector& gradient,double residual,double weight) {
  for(unsigned a=0;a<s.size;++a)for(unsigned axis=0;axis<2;++axis) {
    const auto i=2*s.indices[a]+axis;const double gi=gradient[i];if(gi==0)continue;
    rhs[i]-=weight*gi*residual;
    for(unsigned b=0;b<=a;++b)for(unsigned other=0;other<2;++other) {
      const auto j=2*s.indices[b]+other;if(j<=i)matrix[i][j]+=weight*gi*gradient[j];
    }
  }
}
bool factor(Matrix& matrix) {
  double trace{};for(unsigned i=0;i<dofs;++i)trace+=matrix[i][i];
  const double damping=trace*1e-9/dofs+1e-14;
  for(unsigned i=0;i<dofs;++i) {
    matrix[i][i]+=damping;const unsigned first=i>bandwidth?i-bandwidth:0;
    for(unsigned j=first;j<=i;++j) {
      for(unsigned k=first;k<j;++k)matrix[i][j]-=matrix[i][k]*matrix[j][k];
      if(i==j) {if(matrix[i][i]<=0||!std::isfinite(matrix[i][i]))return false;matrix[i][i]=std::sqrt(matrix[i][i]);}
      else matrix[i][j]/=matrix[j][j];
    }
  }
  return true;
}
void backsolve(const Matrix& matrix,Vector& rhs) {
  for(unsigned i=0;i<dofs;++i) {
    const unsigned first=i>bandwidth?i-bandwidth:0;
    for(unsigned j=first;j<i;++j)rhs[i]-=matrix[i][j]*rhs[j];
    rhs[i]/=matrix[i][i];
  }
  for(int i=static_cast<int>(dofs)-1;i>=0;--i) {
    for(unsigned j=static_cast<unsigned>(i)+1;j<std::min(dofs,static_cast<unsigned>(i)+bandwidth+1);++j)rhs[i]-=matrix[j][i]*rhs[j];
    rhs[i]/=matrix[i][i];
  }
}
Vector determinant_gradient(const Sample& s,Point du,Point dv) {
  Vector gradient{};
  if(s.affine_axis) {
    const auto i=2*s.indices[0];gradient[i]=s.affine_gradient.x;gradient[i+1]=s.affine_gradient.y;
    return gradient;
  }
  for(unsigned k=0;k<s.size;++k) {
    const auto i=s.indices[k];const auto g=from_frame(s,{(s.u[i]*dv.y-s.v[i]*du.y)/s.denominator,
        (s.v[i]*du.x-s.u[i]*dv.x)/s.denominator});
    gradient[2*i]=g.x;gradient[2*i+1]=g.y;
  }
  return gradient;
}
void prepare_hessian(Problem& problem) {
  for(unsigned i=0;i<dofs;++i)problem.fixed_hessian[i][i]=regularization;
  Vector unused{};
  for(const auto& s:problem.shape)for(unsigned component=0;component<4;++component) {
    Vector gradient{};
    for(unsigned k=0;k<s.size;++k) {
      const auto i=s.indices[k];const double a=component<2?s.u[i]*problem.sx:s.v[i]*problem.sy;
      const auto g=from_frame(s,component%2==0?Point{a,0}:Point{0,a});
      gradient[2*i]=g.x;gradient[2*i+1]=g.y;
    }
    add_row(problem.fixed_hessian,unused,s,gradient,0,s.weight);
  }
}
Vector second_order_correction(const Problem& problem,const Coefficients& coefficients,
                               const Matrix& factored,const Vector& step) {
  Vector correction{};
  for(const auto& s:problem.orientation) {
    if(s.affine_axis)continue; // An affine corner limit has no quadratic remainder.
    const auto [du,dv]=derivatives(s,coefficients);
    if(s.multiplier+problem.penalty*deficit(s,du,dv)<=0)continue;
    Point delta_u{},delta_v{};
    for(unsigned k=0;k<s.size;++k) {
      const auto i=s.indices[k];const auto delta=into_frame(s,{step[2*i],step[2*i+1]});
      delta_u=add(delta_u,mul(delta,s.u[i]));delta_v=add(delta_v,mul(delta,s.v[i]));
    }
    const double remainder=cross(delta_u,delta_v)/s.denominator;
    const auto gradient=determinant_gradient(s,du,dv);
    for(unsigned k=0;k<s.size;++k)for(unsigned axis=0;axis<2;++axis) {
      const auto i=2*s.indices[k]+axis;correction[i]-=.5*problem.penalty*gradient[i]*remainder;
    }
  }
  backsolve(factored,correction);
  double step_norm{},correction_norm{};
  for(unsigned i=0;i<dofs;++i) {step_norm+=step[i]*step[i];correction_norm+=correction[i]*correction[i];}
  if(!std::isfinite(correction_norm)||correction_norm>.25*step_norm)correction.fill(0);
  return correction;
}
enum class SolveState { failed, progress, converged };
struct ConstraintState final {unsigned updates{};double previous{1e300};};
SolveState minimize(const Problem& problem,Coefficients& coefficients,unsigned& budget,unsigned pause_at) {
  // The fixed shape objective is independent of orientation constraint discovery.
  // Rotations minimize the area-anchored ARAP term. This inner solve minimizes
  // the inequality augmented Lagrangian, not a pose-dependent shape penalty.
  std::vector<unsigned char> modelled(problem.orientation.size());
  std::vector<std::size_t> activated;activated.reserve(problem.orientation.size());
  MeritCache merit;merit.orientation.resize(problem.orientation.size());merit.shape.resize(problem.shape.size());
  const bool compare_merit=vecto::platform::environment_set("VECTO_FIT_MERIT_CHECK");
  for(;budget<768;) {
    ++budget;std::fill(modelled.begin(),modelled.end(),0);
    auto matrix=problem.fixed_hessian;Vector rhs{};
    for(unsigned i=0;i<count;++i) {
      rhs[2*i]=-regularization*coefficients[i].x;rhs[2*i+1]=-regularization*coefficients[i].y;
    }
    for(std::size_t index=0;index<problem.orientation.size();++index) {
      const auto& s=problem.orientation[index];
      const auto [du,dv]=derivatives(s,coefficients);
      const double h=deficit(s,coefficients)+s.multiplier/problem.penalty;
      if(h<=0)continue;
      modelled[index]=1;
      add_row(matrix,rhs,s,determinant_gradient(s,du,dv),-h,.5*problem.penalty);
    }
    for(const auto& s:problem.shape) {
      const auto [du,dv]=derivatives(s,coefficients);const auto residual=shape_residual(du,dv,problem);
      for(unsigned k=0;k<s.size;++k) {
        const auto i=s.indices[k];const double a=s.u[i]*problem.sx,b=s.v[i]*problem.sy;
        const auto g=from_frame(s,{a*residual[0]+b*residual[2],a*residual[1]+b*residual[3]});
        rhs[2*i]-=s.weight*g.x;rhs[2*i+1]-=s.weight*g.y;
      }
    }
    const auto gradient=rhs;auto model=matrix;
    if(!factor(matrix))return SolveState::failed;
    backsolve(matrix,rhs);
    double decrement{},gradient_norm{},coefficient_norm{};
    for(unsigned i=0;i<dofs;++i) {decrement+=gradient[i]*rhs[i];gradient_norm=std::hypot(gradient_norm,gradient[i]);}
    for(const auto p:coefficients)coefficient_norm=std::hypot(coefficient_norm,p.x,p.y);
    const double current=energy(problem,coefficients);
    if(vecto::platform::environment_set("VECTO_FIT_PROFILE")&&budget%128==0)std::fprintf(stderr,"objective iteration %u energy %.12g decrement %.12g gradient %.12g\n",budget,current,decrement,gradient_norm);
    if(!std::isfinite(current)||!std::isfinite(decrement))return SolveState::failed;
    const double gradient_tolerance=std::min(1e-8,.25*problem.penalty*problem.tolerance);
    if(decrement<=1e-12*(1+std::abs(current))&&
       gradient_norm<=gradient_tolerance*std::hypot(1.,coefficient_norm))return SolveState::converged;
    if(decrement<=0)return SolveState::failed;
    auto merit_start=std::chrono::steady_clock::now();prepare_merit(problem,coefficients,merit);
    problem.merit_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-merit_start).count();
    ++problem.merit_iterates;bool merit_mismatch=false;
    const auto line_search=[&] {
      double step=1;Vector correction{};
      const auto accept=[&](const Coefficients& trial,double alpha) {
        merit_start=std::chrono::steady_clock::now();const long double change=energy_change(problem,coefficients,trial,&merit);
        problem.merit_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-merit_start).count();++problem.merit_trials;
        const auto accepted_change=[&](long double value) {return std::isfinite(value)&&value<0&&value<=-1e-4L*alpha*decrement;};
        if(compare_merit) {
          const long double direct=energy_change(problem,coefficients,trial);
          if(std::isfinite(change)!=std::isfinite(direct)||(std::isfinite(change)&&change!=direct)||accepted_change(change)!=accepted_change(direct)) {
            std::fprintf(stderr,"Fit cached merit mismatch %.21Lg versus %.21Lg\n",change,direct);merit_mismatch=true;return false;
          }
        }
        if(!accepted_change(change))return false;
        coefficients=trial;return true;
      };
      for(unsigned attempt=0;attempt<28;++attempt,step*=.5) {
        auto next=coefficients;
        for(unsigned i=0;i<count;++i)next[i]=add(next[i],add(mul({rhs[2*i],rhs[2*i+1]},step),
            mul({correction[2*i],correction[2*i+1]},step*step)));
        if(accept(next,step))return true;
        if(attempt==0) {
          correction=second_order_correction(problem,coefficients,matrix,rhs);next=coefficients;
          for(unsigned i=0;i<count;++i)next[i]=add(next[i],{rhs[2*i]+correction[2*i],rhs[2*i+1]+correction[2*i+1]});
          if(accept(next,1))return true;
        }
      }
      return false;
    };
    bool accepted=line_search();
    if(merit_mismatch)return SolveState::failed;
    if(!accepted) {
      // Enrich only after the active-only direction exhausts the actual merit
      // search. Freeze its exact gradient and base iterate throughout this
      // bounded rescue; inactive rows contribute curvature, never a new RHS.
      bool refactored=false;
      for(unsigned pass=0;pass<5;++pass) {
        activated.clear();
        for(std::size_t index=0;index<problem.orientation.size();++index) {
          if(modelled[index])continue;
          const auto& s=problem.orientation[index];const auto [du,dv]=derivatives(s,coefficients);
          const auto g=determinant_gradient(s,du,dv);
          double predicted=deficit(s,coefficients)+s.multiplier/problem.penalty;
          for(unsigned k=0;k<s.size;++k) {
            const auto i=2*s.indices[k];predicted-=g[i]*rhs[i]+g[i+1]*rhs[i+1];
          }
          if(predicted>0)activated.push_back(index);
        }
        if(activated.empty())break;
        if(pass==4) {
          activated.clear();
          for(std::size_t index=0;index<modelled.size();++index)if(!modelled[index])activated.push_back(index);
        }
        if(budget>=768)return SolveState::failed;
        Vector unused{};
        for(const auto index:activated) {
          const auto& s=problem.orientation[index];const auto [du,dv]=derivatives(s,coefficients);
          add_row(model,unused,s,determinant_gradient(s,du,dv),0,.5*problem.penalty);modelled[index]=1;
        }
        ++budget;matrix=model;rhs=gradient;
        if(!factor(matrix))return SolveState::failed;
        backsolve(matrix,rhs);refactored=true;
        decrement=0;for(unsigned i=0;i<dofs;++i)decrement+=gradient[i]*rhs[i];
        if(!std::isfinite(decrement)||decrement<=0)return SolveState::failed;
      }
      // This retry has a fresh step and SOC from the matching new factor. A
      // smaller model-dependent decrement is not a new convergence decision.
      if(refactored)accepted=line_search();
    }
    if(!accepted||merit_mismatch)return SolveState::failed;
    // A soft stop occurs only after an accepted step, including its complete
    // rescue transaction. It never converts an exhausted hard budget to success.
    if(pause_at<768&&budget>=pause_at&&budget<768-24)return SolveState::progress;
  }
  return SolveState::failed;
}
SolveState constrain(Problem& problem,Coefficients& coefficients,unsigned& budget,
                     ConstraintState& state,unsigned pause_at) {
  while(state.updates<32) {
    const auto result=minimize(problem,coefficients,budget,pause_at);
    if(result!=SolveState::converged)return result;
    double violation{},complementarity{};
    for(auto& s:problem.orientation) {
      const double h=deficit(s,coefficients);
      s.multiplier=std::max(0.,s.multiplier+problem.penalty*h);
      if(!std::isfinite(s.multiplier))return SolveState::failed;
      violation=std::max(violation,h);complementarity=std::max(complementarity,std::abs(s.multiplier*h));
    }
    if(vecto::platform::environment_set("VECTO_FIT_PROFILE"))std::fprintf(stderr,"constraints outer %u budget %u penalty %.8g violation %.12g complementarity %.12g\n",state.updates,budget,problem.penalty,violation,complementarity);
    ++state.updates;
    if(violation<=problem.tolerance&&complementarity<=1e-8)return SolveState::converged;
    if(violation>.25*state.previous)problem.penalty=std::min(1e6,problem.penalty*4);
    state.previous=violation;
  }
  return SolveState::failed;
}
bool stationary(const Problem& problem,const Coefficients& coefficients) {
  Vector gradient{};double norm{},violation{},complementarity{};
  for(unsigned i=0;i<count;++i) {
    gradient[2*i]=regularization*coefficients[i].x;gradient[2*i+1]=regularization*coefficients[i].y;
    norm=std::hypot(norm,coefficients[i].x,coefficients[i].y);
  }
  for(const auto& s:problem.orientation) {
    const auto [du,dv]=derivatives(s,coefficients);const auto g=determinant_gradient(s,du,dv);
    const double h=deficit(s,coefficients);
    violation=std::max(violation,h);complementarity=std::max(complementarity,std::abs(s.multiplier*h));
    for(unsigned k=0;k<s.size;++k)for(unsigned axis=0;axis<2;++axis) {
      const auto i=2*s.indices[k]+axis;gradient[i]-=.5*s.multiplier*g[i];
    }
  }
  for(const auto& s:problem.shape) {
    const auto [du,dv]=derivatives(s,coefficients);const auto r=shape_residual(du,dv,problem);
    for(unsigned k=0;k<s.size;++k) {
      const auto i=s.indices[k];const double a=s.u[i]*problem.sx,b=s.v[i]*problem.sy;
      const auto g=from_frame(s,{a*r[0]+b*r[2],a*r[1]+b*r[3]});
      gradient[2*i]+=s.weight*g.x;gradient[2*i+1]+=s.weight*g.y;
    }
  }
  double gradient_norm{};for(const double g:gradient)gradient_norm=std::hypot(gradient_norm,g);
  return std::isfinite(gradient_norm)&&gradient_norm<=1e-8*std::hypot(1.,norm)&&violation<=problem.tolerance&&complementarity<=1e-8;
}
SurfaceOffset local_offset(const SurfacePatch& patch,const Coefficients& coefficients) {
  SurfaceOffset result;const double su=(patch.u1-patch.u0)/3,sv=(patch.v1-patch.v0)/3;
  std::array<std::pair<Axis,Axis>,3> ub,vb;
  for(unsigned i=0;i<3;++i) {
    ub[i]=spline_basis(std::lerp(patch.u0,patch.u1,i*.5));vb[i]=spline_basis(std::lerp(patch.v0,patch.v1,i*.5));
  }
  // Carry analytic displacement jets through tiny intervals. Rounded positional
  // handles cannot be differentiated reliably by dividing their difference by du/dv.
  std::array<std::array<Point,4>,9> jets{};
  for(unsigned y=0;y<3;++y)for(unsigned x=0;x<3;++x) {
    const auto& [u,du]=ub[x];const auto& [v,dv]=vb[y];auto& jet=jets[y*3+x];
    for(unsigned j=0;j<width;++j)for(unsigned i=0;i<width;++i) {
      const auto c=coefficients[j*width+i];jet[0]=add(jet[0],mul(c,u[i]*v[j]));jet[1]=add(jet[1],mul(c,du[i]*v[j]));
      jet[2]=add(jet[2],mul(c,u[i]*dv[j]));jet[3]=add(jet[3],mul(c,du[i]*dv[j]));
    }
  }
  for(int y=0;y<2;++y)for(int x=0;x<2;++x) {
    const auto& jet=jets[y*6+x*2];const auto p=jet[0],a=jet[1],b=jet[2],mixed=jet[3];
    const int i=x?3:0,j=y?3:0,sx=x?-1:1,sy=y?-1:1;
    result.controls[j*4+i]=p;result.controls[j*4+i+sx]=add(p,mul(a,sx*su));result.controls[(j+sy)*4+i]=add(p,mul(b,sy*sv));
    result.controls[(j+sy)*4+i+sx]=add(add(p,add(mul(a,sx*su),mul(b,sy*sv))),mul(mixed,sx*sy*su*sv));
  }
  std::array<Cubic,3> du{},dv{};
  for(unsigned k=0;k<3;++k) {
    const auto& a=jets[k];const auto& b=jets[6+k];
    du[k]={a[1],add(a[1],mul(a[3],sv)),sub(b[1],mul(b[3],sv)),b[1]};
    const auto& c=jets[k*3];const auto& d=jets[k*3+2];
    dv[k]={c[2],add(c[2],mul(c[3],su)),sub(d[2],mul(d[3],su)),d[2]};
  }
  const auto middle=[](Point a,Point b,Point c) {return add(b,mul(add(sub(b,a),sub(b,c)),.5));};
  for(unsigned k=0;k<4;++k) {
    result.du_controls[k*3]=du[0][k];result.du_controls[k*3+1]=middle(du[0][k],du[1][k],du[2][k]);result.du_controls[k*3+2]=du[2][k];
    result.dv_controls[k]=dv[0][k];result.dv_controls[k+4]=middle(dv[0][k],dv[1][k],dv[2][k]);result.dv_controls[k+8]=dv[2][k];
  }
  return result;
}
struct Certificate { Point witness{};MarginWitnesses additional;bool valid{};std::size_t work{}; };
bool certify_plan(const std::vector<SurfacePatch>& patches,double scale,double margin,
                  std::size_t& total_work,std::vector<Certificate>& certificates) {
  constexpr std::size_t plan_budget=262144,patch_budget=16384;
  std::vector<std::size_t> pending;pending.reserve(patches.size());
  for(std::size_t i=0;i<patches.size();++i)pending.push_back(i);
  while(!pending.empty()) {
    if(total_work==plan_budget)return false;
    const auto remaining=plan_budget-total_work,jobs=(pending.size()+31)/32;
    std::vector<std::size_t> used(jobs);
    std::vector<unsigned char> retry(pending.size());
    // Assign work before dispatch. Unused shares return to the next pass;
    // only budget-limited proofs are retried, in deterministic source order.
    parallel_work(jobs,pending.size()*2048,[&](std::size_t job) {
      auto available=remaining/jobs+(job<remaining%jobs?1:0);
      for(std::size_t p=job*32;p<std::min(pending.size(),(job+1)*32);++p) {
        if(!available) {retry[p]=1;continue;}
        const auto allowance=std::min(available,patch_budget),i=pending[p];
        std::size_t work{};auto& result=certificates[i];
        result.valid=has_orientation_margin(patches[i],scale,margin,&result.witness,&work,allowance,&result.additional);
        result.work+=work;used[job]+=work;available-=work;
        retry[p]=!result.valid&&work==allowance&&allowance<patch_budget;
      }
    });
    for(const auto work:used)total_work+=work;
    std::vector<std::size_t> next;
    for(std::size_t i=0;i<pending.size();++i)if(retry[i])next.push_back(pending[i]);
    pending=std::move(next);
  }
  return true;
}
} // namespace
bool optimize_envelope(const Envelope& envelope,const std::array<double,16>& preservation,std::vector<SurfacePatch>& output) {
  Problem problem;const double scale=envelope.prepared->scale,area=envelope.prepared->area;
  if(!std::isfinite(scale)||!std::isfinite(area)||scale<=0||area<=0)return false;
  const auto& cage=envelope.cage;
  const double aspect=std::sqrt(cage.height)/std::sqrt(cage.width);
  const double area_scale=scale/std::sqrt(area);
  problem.sx=area_scale*aspect;problem.sy=area_scale/aspect;
  // The global affine-in-each-quadrant reserve consumes at most 5% of
  // the target's Jacobian-area budget. It is independent of pose and discovery.
  problem.clearance=std::min(clearance,.1*((area/scale)/scale));
  problem.tolerance=std::min(1e-8,problem.clearance*1e-7);
  if(!std::isfinite(problem.sx)||!std::isfinite(problem.sy)||problem.sx<=0||problem.sy<=0||
     !std::isfinite(problem.clearance)||problem.clearance<=0||!std::isfinite(problem.tolerance)||problem.tolerance<=0)return false;
  for(unsigned y=0;y<=16;++y)for(unsigned x=0;x<=16;++x) {
    auto s=sample(envelope,x/16.,y/16.);s.minimum=problem.clearance*s.radius;
    if(s.radius>0&&add_constraint(problem,s)==ConstraintInsert::full)return false;
  }
  // Geometric corners create genuine one-sided derivative seams. Seed both
  // sides on the fixed transverse grid, with the same global reserve.
  for(unsigned side=0;side<4;++side) {
    const auto& spans=envelope.sides[side];
    for(std::size_t i=1;i<spans.size();++i) {
      const auto a=spans[i-1].derivatives.back(),b=spans[i].derivatives.front();
      if(dot(a,b)>=(1-1e-8)*length(a)*length(b))continue;
      const double seam=spans[i].start;
      for(unsigned j=0;j<=16;++j)for(const double direction:{-1.,1.}) {
        const double u=side%2==0?seam:j/16.,v=side%2==0?j/16.:seam;
        const double lookup_u=side%2==0?std::nextafter(u,u+direction):u;
        const double lookup_v=side%2==0?v:std::nextafter(v,v+direction);
        auto s=sample(envelope,u,v,&envelope.patches[envelope.patch_at(lookup_u,lookup_v)]);
        s.minimum=problem.clearance*s.radius;
        if(s.radius>0&&add_constraint(problem,s)==ConstraintInsert::full)return false;
      }
    }
  }
  for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x) {
    const double u=(x+.5)/16,v=(y+.5)/16,weight=.1*preservation_at(preservation,u,v)/256;
    if(weight>0) {auto s=sample(envelope,u,v);s.weight=weight;problem.shape.push_back(s);}
  }
  if(!add_corner_limits(problem,envelope))return false;
  prepare_hessian(problem);
  std::vector<unsigned> correction_cells;correction_cells.reserve(envelope.patches.size());
  for(const auto& patch:envelope.patches) {
    if(!(patch.u0>=0&&patch.u0<patch.u1&&patch.u1<=1&&patch.v0>=0&&patch.v0<patch.v1&&patch.v1<=1))return false;
    const auto x=static_cast<unsigned>(patch.u0*correction_spans),y=static_cast<unsigned>(patch.v0*correction_spans);
    if(patch.u1>static_cast<double>(x+1)/correction_spans||patch.v1>static_cast<double>(y+1)/correction_spans)return false;
    correction_cells.push_back(y*correction_spans+x);
  }
  Coefficients coefficients{};unsigned budget{};std::size_t certificate_work{};
  ConstraintState constraint_state;bool slice_solve=true;
  std::optional<Coefficients> certified_coefficients;std::vector<SurfacePatch> certified_candidate;
  using Clock=std::chrono::steady_clock;
  double solving_ms{},preparing_ms{},certifying_ms{};
  // Elevation is invariant during this pose's solve. Every refinement adds its
  // current world-space correction to these immutable bases, never a prior fit.
  std::vector<SurfacePatch> bases(envelope.patches.size());
  const auto prepare_work=bases.size()*2048;
  const auto base_start=Clock::now();
  parallel_work((bases.size()+31)/32,prepare_work,[&](std::size_t batch) {
    for(std::size_t i=batch*32;i<std::min(bases.size(),(batch+1)*32);++i)
      bases[i]=offset_surface(envelope.patches[i],SurfaceOffset{});
  });
  preparing_ms+=std::chrono::duration<double,std::milli>(Clock::now()-base_start).count();
  for(unsigned refinement=0;refinement<32;++refinement) {
    auto stage=Clock::now();
    // Reserve the final proof opportunity and final solve quantum for finishing.
    const auto pause_at=slice_solve&&refinement<31&&budget+24<768?budget+24:768;
    const auto result=constrain(problem,coefficients,budget,constraint_state,pause_at);
    if(result==SolveState::failed||(result==SolveState::converged&&!stationary(problem,coefficients))) {if(vecto::platform::environment_set("VECTO_FIT_PROFILE"))std::fprintf(stderr,"objective failed refinement %u budget %u\n",refinement,budget);return false;}
    if(result==SolveState::converged&&certified_coefficients&&coefficients==*certified_coefficients) {
      output=std::move(certified_candidate);return true;
    }
    solving_ms+=std::chrono::duration<double,std::milli>(Clock::now()-stage).count();stage=Clock::now();
    auto physical=coefficients;for(auto& p:physical)p=mul(p,scale);
    std::array<SurfaceOffset,correction_spans*correction_spans> offsets;
    for(unsigned y=0;y<correction_spans;++y)for(unsigned x=0;x<correction_spans;++x) {
      SurfacePatch cell;cell.u0=static_cast<double>(x)/correction_spans;cell.u1=static_cast<double>(x+1)/correction_spans;
      cell.v0=static_cast<double>(y)/correction_spans;cell.v1=static_cast<double>(y+1)/correction_spans;
      offsets[y*correction_spans+x]=local_offset(cell,physical);
    }
    std::vector<SurfacePatch> candidate(envelope.patches.size());
    std::vector<Certificate> certificates(candidate.size());
    parallel_work((candidate.size()+31)/32,prepare_work,[&](std::size_t batch) {
      for(std::size_t i=batch*32;i<std::min(candidate.size(),(batch+1)*32);++i) {
        const auto& patch=envelope.patches[i];const auto cell=correction_cells[i];const auto& coarse=offsets[cell];
        const auto x=cell%correction_spans,y=cell/correction_spans;
        const double u0=patch.u0*correction_spans-x,u1=patch.u1*correction_spans-x;
        const double v0=patch.v0*correction_spans-y,v1=patch.v1*correction_spans-y;
        SurfaceOffset offset;
        restrict_surface(coarse.controls,3,3,u0,u1,v0,v1,offset.controls);
        restrict_surface(coarse.du_controls,2,3,u0,u1,v0,v1,offset.du_controls);
        restrict_surface(coarse.dv_controls,3,2,u0,u1,v0,v1,offset.dv_controls);
        candidate[i]=offset_surface(bases[i],offset);
      }
    });
    preparing_ms+=std::chrono::duration<double,std::milli>(Clock::now()-stage).count();stage=Clock::now();
    if(!certify_plan(candidate,scale,problem.clearance*(1-1e-5),certificate_work,certificates))return false;
    certifying_ms+=std::chrono::duration<double,std::milli>(Clock::now()-stage).count();
    struct Witness {std::size_t patch;Point uv;};
    std::vector<Witness> witnesses;std::size_t failed_patches{};
    for(std::size_t i=0;i<candidate.size();++i)if(!certificates[i].valid) {
      ++failed_patches;const auto first=witnesses.size();const auto& certificate=certificates[i];
      const auto append=[&](Point uv) {
        for(std::size_t j=first;j<witnesses.size();++j)if(witnesses[j].uv==uv)return;
        witnesses.push_back({i,uv});
      };
      append(certificate.witness);
      for(std::size_t j=0;j<certificate.additional.count;++j)append(certificate.additional.points[j]);
    }
    if(vecto::platform::environment_set("VECTO_FIT_PROFILE"))std::fprintf(stderr,"objective %s refinement %u budget %u failures %zu witnesses %zu\n",result==SolveState::converged?"converged":"progress",refinement,budget,failed_patches,witnesses.size());
    if(witnesses.empty()) {
      if(result==SolveState::progress) {
        certified_coefficients=coefficients;certified_candidate=std::move(candidate);slice_solve=false;continue;
      }
      if(vecto::platform::environment_set("VECTO_FIT_TIMING"))std::fprintf(stderr,"Fit stages solve %.9g ms prepare %.9g ms certify %.9g ms refinements %u solves %u patches %zu merit %.9g ms iterates %zu trials %zu\n",solving_ms,preparing_ms,certifying_ms,refinement+1,budget,candidate.size(),problem.merit_ms,problem.merit_iterates,problem.merit_trials);
      output=std::move(candidate);return true;
    }
    std::vector<double> distances(witnesses.size(),2.);std::size_t chosen{};
    unsigned inserted{};double new_violation_norm{};
    for(std::size_t examined=0;inserted<16&&examined<witnesses.size();++examined) {
      const auto witness=witnesses[chosen].uv;
      auto s=sample(envelope,witness.x,witness.y,&envelope.patches[witnesses[chosen].patch]);
      s.minimum=problem.clearance*s.radius;
      // Every witness refines the same globally certified reserve.
      if(s.radius>0) {
        const double h=deficit(s,coefficients);if(!std::isfinite(h))return false;
        if(h>0) {
          const auto insertion=add_constraint(problem,s);
          if(insertion==ConstraintInsert::full)return false;
          inserted+=insertion==ConstraintInsert::added;
          if(insertion==ConstraintInsert::added)new_violation_norm=std::hypot(new_violation_norm,h);
        }
      }
      distances[chosen]=-1;
      for(std::size_t j=0;j<witnesses.size();++j)if(distances[j]>=0) {
        const auto delta=sub(witnesses[j].uv,witness);
        distances[j]=std::min(distances[j],dot(delta,delta));
      }
      chosen=static_cast<std::size_t>(std::max_element(distances.begin(),distances.end())-distances.begin());
    }
    if(!inserted) {
      if(result==SolveState::converged)return false;
      slice_solve=false;continue;
    }
    // Only new constraints begin a new finite-problem AL schedule. Pure pauses
    // retain the previous violation, outer-update count and unscaled multipliers.
    constraint_state={};slice_solve=true;
    // Limit a newly activated penalty's energy relative to the actual objective.
    // Tiny late violations retain their already-converged penalty strength.
    if(new_violation_norm>0) {
      const double objective=objective_norm(problem,coefficients);
      if(!std::isfinite(objective)||!std::isfinite(new_violation_norm))return false;
      if(new_violation_norm>objective*std::sqrt(2/problem.penalty)) {
        const double ratio=objective/new_violation_norm;
        // At a zero objective the ordinary initial penalty is the fallback.
        problem.penalty=std::min(problem.penalty,std::max(initial_penalty,2*ratio*ratio));
      }
    }
  }
  return false;
}
} // namespace vecto::core::fit_detail
