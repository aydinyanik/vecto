#include "fit_curve_merit.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

namespace vecto::core::fit_detail::optimization {
namespace {
bool identity_frame(Point frame) noexcept {
  if constexpr(std::numeric_limits<double>::is_iec559&&sizeof(double)==sizeof(std::uint64_t))
    return std::bit_cast<std::uint64_t>(frame.x)==0x3ff0000000000000ULL&&
        (std::bit_cast<std::uint64_t>(frame.y)&0x7fffffffffffffffULL)==0;
  else
    return false;
}
bool identity_safe(long double value) noexcept {
  // These values are converted binary64 coefficients or their wide differences.
  // A wider exponent range keeps every nonzero finite input normal, even with FTZ.
  if constexpr(std::numeric_limits<long double>::min_exponent<=std::numeric_limits<double>::min_exponent-std::numeric_limits<double>::digits&&
      std::numeric_limits<long double>::max_exponent>std::numeric_limits<double>::max_exponent)return std::isfinite(value);
  else if constexpr(sizeof(long double)==sizeof(double)&&std::numeric_limits<long double>::digits==std::numeric_limits<double>::digits&&
      std::numeric_limits<double>::is_iec559&&sizeof(double)==sizeof(std::uint64_t)) {
    const auto magnitude=std::bit_cast<std::uint64_t>(static_cast<double>(value))&0x7fffffffffffffffULL;
    return magnitude==0||(magnitude>=0x0010000000000000ULL&&magnitude<0x7ff0000000000000ULL);
  }
  else
    return false;
}
} // namespace
void prepare_merit(const Problem& problem,const Coefficients& current,MeritCache& cache) {
  cache.identity_inputs=true;
  for(unsigned i=0;i<count;++i) {
    cache.current[i]={current[i].x,current[i].y};
    cache.identity_inputs&=identity_safe(cache.current[i][0])&&identity_safe(cache.current[i][1]);
  }
  const auto jets=[&](const Sample& s) {
    WideJets values{s.du.x,s.du.y,s.dv.x,s.dv.y,0,0,0,0};
    if(cache.identity_inputs&&identity_frame(s.frame)) {
      for(unsigned k=0;k<s.size;++k) {
        const auto i=s.indices[k];const auto& c=cache.current[i];
        values[0]+=c[0]*s.u[i];values[1]+=c[1]*s.u[i];values[2]+=c[0]*s.v[i];values[3]+=c[1]*s.v[i];
      }
      return values;
    }
    for(unsigned k=0;k<s.size;++k) {
      const auto i=s.indices[k];const auto& c=cache.current[i];
      const long double qx=s.frame.x*c[0]+s.frame.y*c[1],qy=s.frame.x*c[1]-s.frame.y*c[0];
      values[0]+=qx*s.u[i];values[1]+=qy*s.u[i];values[2]+=qx*s.v[i];values[3]+=qy*s.v[i];
    }
    return values;
  };
  for(std::size_t index=0;index<problem.orientation.size();++index) {
    const auto& s=problem.orientation[index];auto& j=cache.orientation[index];long double h{};
    if(s.affine_axis) {
      const auto& c=cache.current[s.indices[0]];
      h=static_cast<long double>(s.minimum)-s.affine_intercept-s.affine_gradient.x*c[0]-s.affine_gradient.y*c[1];
    } else {j=jets(s);h=(s.minimum-(j[0]*j[3]-j[1]*j[2]))/s.denominator;}
    j[4]=s.multiplier+problem.penalty*h;
  }
  for(std::size_t index=0;index<problem.shape.size();++index) {
    const auto& s=problem.shape[index];auto& j=cache.shape[index];j=jets(s);
    for(unsigned k=0;k<4;++k)j[k]*=k<2?problem.sx:problem.sy;
    j[4]=j[0]+j[3];j[5]=j[1]-j[2];j[6]=std::sqrt(j[4]*j[4]+j[5]*j[5]);
  }
}
long double energy_change(const Problem& problem,const Coefficients& current,const Coefficients& next,
                          const MeritCache* cache) {
  std::array<WidePoint,count> deltas;bool identity_deltas=true;
  for(unsigned i=0;i<count;++i) {
    deltas[i]={static_cast<long double>(next[i].x)-static_cast<long double>(current[i].x),
        static_cast<long double>(next[i].y)-static_cast<long double>(current[i].y)};
    identity_deltas&=identity_safe(deltas[i][0])&&identity_safe(deltas[i][1]);
  }
  long double result{},compensation{};
  const auto accumulate=[&](long double value) {
    const long double sum=result+value;
    compensation+=std::abs(result)>=std::abs(value)?(result-sum)+value:(value-sum)+result;
    result=sum;
  };
  for(unsigned i=0;i<count;++i) {
    const long double x=current[i].x,y=current[i].y,dx=deltas[i][0],dy=deltas[i][1];
    accumulate(regularization*(dx*(2*x+dx)+dy*(2*y+dy)));
  }
  // Evaluate the mathematical merit change directly. Subtracting two complete
  // binary64 energies can erase a valid final Newton step near stationarity.
  const auto jets=[&](const Sample& s,const WideJets* base) {
    std::array<long double,8> values{s.du.x,s.du.y,s.dv.x,s.dv.y,0,0,0,0};
    if(base)std::copy_n(base->begin(),4,values.begin());
    if(base&&identity_deltas&&identity_frame(s.frame)) {
      for(unsigned k=0;k<s.size;++k) {
        const auto i=s.indices[k];const auto& d=deltas[i];
        values[4]+=d[0]*s.u[i];values[5]+=d[1]*s.u[i];values[6]+=d[0]*s.v[i];values[7]+=d[1]*s.v[i];
      }
      return values;
    }
    for(unsigned k=0;k<s.size;++k) {
      const auto i=s.indices[k];
      const long double dx=deltas[i][0],dy=deltas[i][1];
      if(!base) {
        const long double x=current[i].x,y=current[i].y,qx=s.frame.x*x+s.frame.y*y,qy=s.frame.x*y-s.frame.y*x;
        values[0]+=qx*s.u[i];values[1]+=qy*s.u[i];values[2]+=qx*s.v[i];values[3]+=qy*s.v[i];
      }
      const long double dqx=s.frame.x*dx+s.frame.y*dy,dqy=s.frame.x*dy-s.frame.y*dx;
      values[4]+=dqx*s.u[i];values[5]+=dqy*s.u[i];values[6]+=dqx*s.v[i];values[7]+=dqy*s.v[i];
    }
    return values;
  };
  for(std::size_t index=0;index<problem.orientation.size();++index) {
    const auto& s=problem.orientation[index];const auto* base=cache?&cache->orientation[index]:nullptr;
    long double h{},dh{};
    if(s.affine_axis) {
      const auto i=s.indices[0];const long double x=current[i].x,y=current[i].y;
      if(!base)h=static_cast<long double>(s.minimum)-s.affine_intercept-s.affine_gradient.x*x-s.affine_gradient.y*y;
      dh=-s.affine_gradient.x*deltas[i][0]-s.affine_gradient.y*deltas[i][1];
    } else {
      const auto j=jets(s,base);
      if(!base)h=(s.minimum-(j[0]*j[3]-j[1]*j[2]))/s.denominator;
      dh=-(j[4]*j[3]-j[5]*j[2]+j[0]*j[7]-j[1]*j[6]+j[4]*j[7]-j[5]*j[6])/s.denominator;
    }
    const long double shifted=base?(*base)[4]:s.multiplier+problem.penalty*h,changed=shifted+problem.penalty*dh;
    if(shifted>0&&changed>0)accumulate(dh*(shifted+.5L*problem.penalty*dh));
    else if(changed>0)accumulate(.5L*changed*(changed/problem.penalty));
    else if(shifted>0)accumulate(-.5L*shifted*(shifted/problem.penalty));
  }
  for(std::size_t index=0;index<problem.shape.size();++index) {
    const auto& s=problem.shape[index];if(s.weight<=0)continue;
    const auto* base=cache?&cache->shape[index]:nullptr;auto j=jets(s,base);
    for(unsigned k=0;k<4;++k) {const double factor=k<2?problem.sx:problem.sy;if(!base)j[k]*=factor;j[k+4]*=factor;}
    const long double a=base?(*base)[4]:j[0]+j[3],b=base?(*base)[5]:j[1]-j[2],da=j[4]+j[7],db=j[5]-j[6],
        norm=base?(*base)[6]:std::sqrt(a*a+b*b),next_norm=std::sqrt((a+da)*(a+da)+(b+db)*(b+db));
    const auto radial_gap=[](long double x,long double y,long double radius) {
      return x>=0?(radius+x>0?y*(y/(radius+x)):0):radius-x;
    };
    long double rotation_change=da;
    if(norm>1e-20||next_norm>1e-20) {
      rotation_change=(da*(2*a+da)+db*(2*b+db))/(norm+next_norm);
      if(norm<=1e-20)rotation_change+=radial_gap(a,b,norm);
      else if(next_norm<=1e-20)rotation_change-=radial_gap(a+da,b+db,next_norm);
    }
    long double norm_change{};for(unsigned k=0;k<4;++k)norm_change+=j[k+4]*(2*j[k]+j[k+4]);
    accumulate(s.weight*(norm_change-2*rotation_change));
  }
  return result+compensation;
}
} // namespace vecto::core::fit_detail::optimization
