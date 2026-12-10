#include "vecto/platform/environment.hpp"
#include "fit_curve_surface.hpp"
#include <cstdio>
#include <cstdlib>

#include <algorithm>
#include <bit>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <limits>

namespace vecto::core::fit_detail {
namespace {
constexpr auto binomials=[] {
  std::array<std::array<double,32>,32> result{};
  for(unsigned n=0;n<32;++n) {
    result[n][0]=1;
    for(unsigned k=1;k<=n;++k)result[n][k]=result[n-1][k-1]+result[n-1][k];
  }
  return result;
}();
double choose(unsigned n,unsigned k) noexcept { return binomials[n][k]; }
std::array<double,32> basis(unsigned n,double t) noexcept {
  std::array<double,32> b{};b[0]=1;
  for(unsigned degree=1;degree<=n;++degree) {
    b[degree]=t*b[degree-1];
    for(unsigned i=degree-1;i>0;--i)b[i]=(1-t)*b[i]+t*b[i-1];
    b[0]*=1-t;
  }
  return b;
}
template<class T> std::pair<std::vector<T>,std::vector<T>> split(std::span<const T> c,double t) {
  std::vector<T> work(c.begin(),c.end()),left(c.size()),right(c.size());
  left.front()=work.front();right.back()=work.back();
  for(std::size_t n=c.size()-1;n>0;--n) {
    for(std::size_t i=0;i<n;++i) {
      if constexpr(std::is_same_v<T,Point>)work[i]=lerp(work[i],work[i+1],t);
      else work[i]=std::lerp(work[i],work[i+1],t);
    }
    left[c.size()-n]=work[0];right[n-1]=work[n-1];
  }
  return {std::move(left),std::move(right)};
}
void interval(std::span<Point> c,double start,double end) noexcept {
  const auto half=[&](double t,bool left) {
    std::array<Point,4> work{},result{};std::copy(c.begin(),c.end(),work.begin());
    result[left?0:c.size()-1]=work[left?0:c.size()-1];
    for(std::size_t n=c.size()-1;n>0;--n) {
      for(std::size_t i=0;i<n;++i)work[i]=lerp(work[i],work[i+1],t);
      result[left?c.size()-n:n-1]=work[left?0:n-1];
    }
    std::copy_n(result.begin(),c.size(),c.begin());
  };
  if(end<1)half(end,true);
  if(start>0)half(start/end,false);
}
std::vector<Point> elevate(std::span<const Point> c,unsigned nu,unsigned nv,unsigned target_u,unsigned target_v) {
  std::vector<Point> result((target_u+1)*(target_v+1));
  std::vector<double> wu((target_u+1)*(nu+1)),wv((target_v+1)*(nv+1));
  for(unsigned x=0;x<=target_u;++x)for(unsigned i=0;i<=nu;++i)if(x>=i&&x-i<=target_u-nu)
    wu[x*(nu+1)+i]=choose(nu,i)*choose(target_u-nu,x-i)/choose(target_u,x);
  for(unsigned y=0;y<=target_v;++y)for(unsigned j=0;j<=nv;++j)if(y>=j&&y-j<=target_v-nv)
    wv[y*(nv+1)+j]=choose(nv,j)*choose(target_v-nv,y-j)/choose(target_v,y);
  for(unsigned y=0;y<=target_v;++y)for(unsigned x=0;x<=target_u;++x)
    for(unsigned j=0;j<=nv;++j)for(unsigned i=0;i<=nu;++i)if(x>=i&&x-i<=target_u-nu&&y>=j&&y-j<=target_v-nv) {
      const double w=wu[x*(nu+1)+i]*wv[y*(nv+1)+j];
      result[y*(target_u+1)+x]=add(result[y*(target_u+1)+x],mul(c[j*(nu+1)+i],w));
    }
  return result;
}
void add_product(std::span<Point> result,std::span<const Point> values,unsigned nu,unsigned nv,
    std::span<const double> u,std::span<const double> v) {
  const auto bu=static_cast<unsigned>(u.size()-1),bv=static_cast<unsigned>(v.size()-1),degree_u=nu+bu,degree_v=nv+bv;
  for(unsigned j=0;j<=nv;++j)for(unsigned i=0;i<=nu;++i)for(unsigned y=0;y<=bv;++y)for(unsigned x=0;x<=bu;++x) {
    const double weight=u[x]*v[y]*choose(nu,i)*choose(bu,x)*choose(nv,j)*choose(bv,y)/choose(degree_u,i+x)/choose(degree_v,j+y);
    auto& value=result[(j+y)*(degree_u+1)+i+x];value=add(value,mul(values[j*(nu+1)+i],weight));
  }
}
double accurate_cross(Point a,Point b) noexcept {
  const double p=a.x*b.y,q=a.y*b.x;
  return (p-q)+(std::fma(a.x,b.y,-p)-std::fma(a.y,b.x,-q));
}
Point derivative_to_frame(Point tangent,Point value) noexcept {
  const double squared=dot(tangent,tangent);
  return {dot(tangent,value)/squared,accurate_cross(tangent,value)/squared};
}
Point derivative_from_frame(Point tangent,Point value) noexcept {
  return add(mul(tangent,value.x),mul({-tangent.y,tangent.x},value.y));
}
bool condition_derivatives(std::vector<Point>& du,std::vector<Point>& dv,const SurfacePatch& patch) {
  // Shared-corner patches already store their analytic tangent frame. Other
  // patches may use any constant positive-determinant conditioning frame.
  if(!patch.smooth_corners) {
    Point tangent=du.front();
    for(const auto value:du)if(length(value)>length(tangent))tangent=value;
    for(const auto value:dv)if(length(value)>length(tangent))tangent=value;
    for(auto& value:du)value={dot(tangent,value),accurate_cross(tangent,value)};
    for(auto& value:dv)value={dot(tangent,value),accurate_cross(tangent,value)};
  }
  double along{},normal{};
  for(const auto value:du) {along=std::max(along,std::abs(value.x));normal=std::max(normal,std::abs(value.y));}
  for(const auto value:dv) {along=std::max(along,std::abs(value.x));normal=std::max(normal,std::abs(value.y));}
  if(!std::isfinite(along)||!std::isfinite(normal)||along<=0||normal<=0)return false;
  // One constant, positive-determinant target-coordinate change per patch.
  // It preserves every Jacobian sign while resolving thin nearly tangent cells;
  // the Bernstein certificate and all its acceptance/work limits are unchanged.
  for(auto& value:du) {value.x/=along;value.y/=normal;}
  for(auto& value:dv) {value.x/=along;value.y/=normal;}
  return true;
}
bool certify(const std::vector<double>& coefficients,unsigned degree,unsigned depth,std::size_t& budget,Rect domain,Point& witness) {
  witness={domain.x+domain.width*.5,domain.y+domain.height*.5};
  if(++budget>16384)return false;
  const auto [lo,hi]=std::minmax_element(coefficients.begin(),coefficients.end());
  // All arithmetic is on translation-free normalized derivatives. This bound
  // accounts for roundoff, not geometric clearance or a tolerated reversed face.
  constexpr double roundoff=128*std::numeric_limits<double>::epsilon();
  if(*hi<=roundoff)return false;
  if(*lo>=-roundoff)return true;
  if(depth==12) {
    double minimum=std::numeric_limits<double>::infinity();
    for(unsigned y=0;y<5;++y)for(unsigned x=0;x<5;++x) {
      const Point p{domain.x+domain.width*x/4.,domain.y+domain.height*y/4.};
      if((p.x==0||p.x==1)&&(p.y==0||p.y==1))continue;
      const auto bx=basis(degree,x/4.),by=basis(degree,y/4.);double value{};
      for(unsigned j=0;j<=degree;++j)for(unsigned i=0;i<=degree;++i)value+=coefficients[j*(degree+1)+i]*bx[i]*by[j];
      if(value<minimum) {minimum=value;witness=p;}
    }
    return false;
  }
  const unsigned stride=degree+1;const bool horizontal=depth%2==0;
  std::vector<double> left(coefficients.size()),right(coefficients.size()),line(stride);
  for(unsigned j=0;j<stride;++j) {
    for(unsigned i=0;i<stride;++i)line[i]=coefficients[horizontal ? j*stride+i : i*stride+j];
    auto halves=split<double>(line,.5);
    for(unsigned i=0;i<stride;++i) {
      const auto at=horizontal ? j*stride+i : i*stride+j;
      left[at]=halves.first[i];right[at]=halves.second[i];
    }
  }
  auto first=domain,second=domain;
  if(horizontal) {first.width*=.5;second.width=first.width;second.x+=first.width;}
  else {first.height*=.5;second.height=first.height;second.y+=first.height;}
  return certify(left,degree,depth+1,budget,first,witness)&&certify(right,degree,depth+1,budget,second,witness);
}
bool interval_margin(const SurfacePatch& patch,double target_scale,double margin) noexcept {
#if defined(__FAST_MATH__) || (defined(__FINITE_MATH_ONLY__) && __FINITE_MATH_ONLY__ != 0) || \
    (defined(_M_FP_FAST) && _M_FP_FAST != 0) || !defined(FE_TONEAREST)
  static_cast<void>(patch);static_cast<void>(target_scale);static_cast<void>(margin);
  return false;
#else
  // Inspect the representation rather than compare with the minimum normal:
  // DAZ arithmetic must not disguise a subnormal control as an exact zero.
  const auto normal_or_zero=[](auto value) {
    using Number=decltype(value);
    if constexpr(sizeof(Number)==sizeof(std::uint64_t)&&std::numeric_limits<Number>::is_iec559&&
        std::numeric_limits<Number>::radix==2&&std::numeric_limits<Number>::digits==53&&
        std::numeric_limits<Number>::max_exponent==1024) {
      const auto magnitude=std::bit_cast<std::uint64_t>(value)&0x7fffffffffffffffULL;
      const auto exponent=magnitude&0x7ff0000000000000ULL;
      return magnitude==0||(exponent!=0&&exponent!=0x7ff0000000000000ULL);
    } else return false;
  };
  if(!normal_or_zero(1.)||std::fegetround()!=FE_TONEAREST)return false;
  for(const double value:{target_scale,margin,patch.derivative_tangent.x,patch.derivative_tangent.y,
      patch.u0,patch.u1,patch.v0,patch.v1})if(!normal_or_zero(value))return false;
  const double infinity=std::numeric_limits<double>::infinity();
  std::array<double,4> a{infinity,-infinity,infinity,-infinity},b=a;
  const auto count=patch.degree*(patch.degree+1);
  for(unsigned i=0;i<count;++i) {
    const auto u=patch.du_controls[i],v=patch.dv_controls[i];
    if(!normal_or_zero(u.x)||!normal_or_zero(u.y)||!normal_or_zero(v.x)||!normal_or_zero(v.y))return false;
    a[0]=std::min(a[0],u.x);a[1]=std::max(a[1],u.x);a[2]=std::min(a[2],u.y);a[3]=std::max(a[3],u.y);
    b[0]=std::min(b[0],v.x);b[1]=std::max(b[1],v.x);b[2]=std::min(b[2],v.y);b[3]=std::max(b[3],v.y);
  }
  bool valid=true;
  const auto outward=[&](double value,bool upper,bool exact_zero) {
    // For normal binary64 round-to-nearest primitives, one outward nextafter
    // encloses the exact result. Unsupported results invalidate the whole bound.
    // Zero is retained only for an algebraically exact zero operation. A
    // flushed/underflowed result, or an unsupported outward endpoint, is unknown.
    if(!valid||!normal_or_zero(value)||(value==0&&!exact_zero)) {valid=false;return 0.;}
    if(value==0)return 0.;
    const double result=std::nextafter(value,upper?infinity:-infinity);
    if(!normal_or_zero(result)||result==0) {valid=false;return 0.;}
    return result;
  };
  const auto multiply=[&](double x,double y,bool upper) {return outward(x*y,upper,x==0||y==0);};
  const auto add_bound=[&](double x,double y,bool upper) {return outward(x+y,upper,x==-y);};
  const auto subtract=[&](double x,double y,bool upper) {return outward(x-y,upper,x==y);};
  const auto divide=[&](double x,double y,bool upper) {return outward(x/y,upper,x==0);};
  // All endpoint products are required: stored derivative components can have
  // either sign. These hulls enclose the global-u/v jets, with no conditioning.
  double positive_lower=infinity,negative_upper=-infinity;
  for(unsigned i=0;i<2;++i)for(unsigned j=0;j<2;++j) {
    positive_lower=std::min(positive_lower,multiply(a[i],b[2+j],false));
    negative_upper=std::max(negative_upper,multiply(a[2+i],b[j],true));
  }
  if(!valid)return false;
  const double determinant_lower=subtract(positive_lower,negative_upper,false);
  if(!valid||determinant_lower<=0)return false;
  // K=|T|^2/target_scale^2 is positive. Only a strictly positive determinant
  // lower bound may be multiplied by K's lower bound without reversing it.
  const double tx_squared=multiply(patch.derivative_tangent.x,patch.derivative_tangent.x,false);
  const double ty_squared=multiply(patch.derivative_tangent.y,patch.derivative_tangent.y,false);
  const double tangent_squared=add_bound(tx_squared,ty_squared,false);
  const double scale_squared=multiply(target_scale,target_scale,true);
  if(!valid||tangent_squared<=0||scale_squared<=0)return false;
  const double factor_lower=divide(tangent_squared,scale_squared,false);
  if(!valid||factor_lower<=0)return false;
  // The caller has checked that each axis stays in one global quadrant half.
  // Use its farthest endpoint distance, not a rounded interior coordinate.
  const double u_max=patch.u1<=.5?patch.u1:subtract(1.,patch.u0,true);
  const double v_max=patch.v1<=.5?patch.v1:subtract(1.,patch.v0,true);
  const double phi_upper=add_bound(u_max,v_max,true);
  const double reserve_upper=multiply(margin,phi_upper,true);
  const double world_lower=multiply(factor_lower,determinant_lower,false);
  const double clearance_lower=subtract(world_lower,reserve_upper,false);
  // Equality and every uncertain bound retain the existing full certificate.
  return valid&&clearance_lower>0;
#endif
}
bool margin_coefficients(const SurfacePatch& patch,long double frame_factor,double margin,std::vector<long double>& residual) {
  const auto n=patch.degree,stride=n+1,degree=2*n-1;
  std::vector<long double> weights(n*stride);
  for(unsigned i=0;i<n;++i)for(unsigned x=0;x<=n;++x)
    weights[i*stride+x]=static_cast<long double>(choose(n-1,i))*choose(n,x)/choose(degree,i+x);
  residual.assign((degree+1)*(degree+1),0);
  std::vector<long double> compensation(residual.size());
  for(unsigned j=0;j<=n;++j)for(unsigned i=0;i<n;++i)
    for(unsigned y=0;y<n;++y)for(unsigned x=0;x<=n;++x) {
      const auto at=(j+y)*(degree+1)+i+x;
      const auto value=weights[i*stride+x]*weights[y*stride+j]*accurate_cross(patch.du_controls[j*n+i],patch.dv_controls[y*stride+x]);
      const auto adjusted=value-compensation[at],next=residual[at]+adjusted;
      compensation[at]=(next-residual[at])-adjusted;residual[at]=next;
    }
  // No proof-only rotation or anisotropic normalization: the determinant of
  // B=[t,perp(t)] is |t|^2. frame_factor=|t|^2/target_scale^2 therefore puts
  // these stored-frame coefficients directly in normalized world-J units.
  // Elevate affine phi by interpolating its endpoint distances, not by
  // subtracting a rounded control abscissa from 1 on a tiny corner interval.
  const long double u0=std::min(patch.u0,1-patch.u0),u1=std::min(patch.u1,1-patch.u1);
  const long double v0=std::min(patch.v0,1-patch.v0),v1=std::min(patch.v1,1-patch.v1);
  for(unsigned j=0;j<=degree;++j)for(unsigned i=0;i<=degree;++i) {
    const auto phi=std::lerp(u0,u1,static_cast<long double>(i)/degree)+std::lerp(v0,v1,static_cast<long double>(j)/degree);
    auto& value=residual[j*(degree+1)+i];
    value=value*frame_factor-margin*phi;
    if(!std::isfinite(value))return false;
  }
  return true;
}
long double residual_line_value(std::span<const long double> values,long double t) noexcept {
  if(t==0)return values.front();
  if(t==1)return values.back();
  std::array<long double,10> work{};std::copy(values.begin(),values.end(),work.begin());
  for(std::size_t n=values.size()-1;n>0;--n)for(std::size_t i=0;i<n;++i)
    work[i]=std::lerp(work[i],work[i+1],t);
  return work[0];
}
long double residual_value(std::span<const long double> coefficients,unsigned degree,double x,double y) noexcept {
  const auto stride=degree+1;
  if(y==0)return residual_line_value(coefficients.first(stride),x);
  if(y==1)return residual_line_value(coefficients.subspan(degree*stride,stride),x);
  std::array<long double,10> rows{};
  for(unsigned j=0;j<stride;++j)rows[j]=residual_line_value(coefficients.subspan(j*stride,stride),x);
  return residual_line_value(std::span<const long double>(rows.data(),stride),y);
}
struct ResidualJet {long double u{},v{},uu{},uv{},vv{};};
ResidualJet residual_jet(std::span<const long double> coefficients,unsigned degree,double x,double y) noexcept {
  // Differentiate the scalar reserve polynomial on the original local box.
  // Its degree is at most nine; no position differences or inverse spans enter.
  const auto derivative=[&](unsigned order_u,unsigned order_v) {
    if(order_u>degree||order_v>degree)return 0.L;
    std::array<long double,100> net{};std::copy(coefficients.begin(),coefficients.end(),net.begin());
    const auto stride=degree+1;auto nu=degree,nv=degree;
    for(unsigned k=0;k<order_u;++k,--nu)for(unsigned j=0;j<=nv;++j)for(unsigned i=0;i<nu;++i)
      net[j*stride+i]=nu*(net[j*stride+i+1]-net[j*stride+i]);
    for(unsigned k=0;k<order_v;++k,--nv)for(unsigned j=0;j<nv;++j)for(unsigned i=0;i<=nu;++i)
      net[j*stride+i]=nv*(net[(j+1)*stride+i]-net[j*stride+i]);
    std::array<long double,10> rows{};
    for(unsigned j=0;j<=nv;++j)rows[j]=residual_line_value(std::span<const long double>(net.data()+j*stride,nu+1),x);
    return residual_line_value(std::span<const long double>(rows.data(),nv+1),y);
  };
  return {derivative(1,0),derivative(0,1),derivative(2,0),derivative(1,1),derivative(0,2)};
}
struct MarginWitnessCollector {
  const SurfacePatch& patch;
  MarginWitnesses* output;
  struct Probe {Point uv{};long double value{};};
  std::array<Probe,4> retained{};
  std::size_t count{};
  void observe(Point uv,long double value) noexcept {
    if(!output||!std::isfinite(value)||value>=0||
       !(uv.x>=patch.u0&&uv.x<=patch.u1&&uv.y>=patch.v0&&uv.y<=patch.v1))return;
    std::array<Probe,5> pool{};const auto previous=std::min(count,retained.size());
    std::copy_n(retained.begin(),previous,pool.begin());pool[previous]={uv,value};const auto candidates=previous+1;
    const auto distance=[&](const Probe& a,const Probe& b) {
      return std::max(std::abs((static_cast<long double>(a.uv.x)-b.uv.x)/(static_cast<long double>(patch.u1)-patch.u0)),
          std::abs((static_cast<long double>(a.uv.y)-b.uv.y)/(static_cast<long double>(patch.v1)-patch.v0)));
    };
    // Deepest first, with coordinate ties independent of observation order.
    const auto before=[](const Probe& a,const Probe& b) {
      if(a.value!=b.value)return a.value<b.value;
      if(a.uv.x!=b.uv.x)return a.uv.x<b.uv.x;
      return a.uv.y<b.uv.y;
    };
    for(std::size_t i=1;i<candidates;++i) {
      const auto probe=pool[i];auto j=i;
      while(j&&before(probe,pool[j-1])) {pool[j]=pool[j-1];--j;}
      pool[j]=probe;
    }
    std::size_t separated{};
    for(std::size_t i=0;i<candidates;++i) {
      bool nearby=false;
      for(std::size_t j=0;j<separated;++j)nearby|=distance(pool[i],pool[j])<=.125L;
      if(!nearby)pool[separated++]=pool[i];
    }
    // Keep the deepest probe, then balance relative violation and separation.
    // These scores only select stored measurements; they never gate a proof.
    count=std::min(separated,retained.size());retained[0]=pool[0];
    std::array<bool,5> selected{};selected[0]=true;
    for(std::size_t slot=1;slot<count;++slot) {
      long double best_score=-1;std::size_t chosen{};
      for(std::size_t i=1;i<separated;++i)if(!selected[i]) {
        long double nearest=1;
        for(std::size_t j=0;j<slot;++j)nearest=std::min(nearest,distance(pool[i],retained[j]));
        const auto score=(pool[i].value/pool[0].value)*nearest*nearest;
        if(score>best_score) {best_score=score;chosen=i;}
      }
      retained[slot]=pool[chosen];selected[chosen]=true;
    }
    output->points={};output->count=count;
    for(std::size_t i=0;i<count;++i)output->points[i]=retained[i].uv;
  }
};
struct MarginProof {
  const SurfacePatch& patch;
  double margin;
  long double frame_factor;
  unsigned degree;
  std::size_t max_work;
  MarginWitnessCollector& collector;
  std::size_t work{};
  bool sampled_negative{},depth_limited{},work_limited{};
  long double minimum{std::numeric_limits<long double>::infinity()};
  Point witness{(patch.u0+patch.u1)*.5,(patch.v0+patch.v1)*.5};
  long double witness_value{std::numeric_limits<long double>::quiet_NaN()};
  bool inspect(Rect domain) {
    bool negative{};
    for(unsigned y=0;y<3;++y)for(unsigned x=0;x<3;++x) {
      const Point uv{std::lerp(patch.u0,patch.u1,domain.x+domain.width*x*.5),
          std::lerp(patch.v0,patch.v1,domain.y+domain.height*y*.5)};
      const auto sample=patch.sample_in_frame(uv.x,uv.y);
      const long double u=uv.x,v=uv.y;
      const auto value=frame_factor*accurate_cross(sample.du,sample.dv)-margin*(std::min(u,1-u)+std::min(v,1-v));
      if(!std::isfinite(value)) {witness=uv;witness_value=value;return true;}
      collector.observe(uv,value);
      const bool corner=(uv.x==0||uv.x==1)&&(uv.y==0||uv.y==1);
      // A legitimate zero at a global corner is a poor refinement witness.
      // This only ranks samples; it never removes a coefficient from the proof.
      if((!corner||value<0)&&value<minimum) {minimum=value;witness=uv;witness_value=value;}
      negative|=value<0;
    }
    return negative;
  }
  bool certify(const std::vector<long double>& coefficients,unsigned depth,Rect domain) {
    if(work>=max_work) {work_limited=true;return false;}
    ++work;
    const auto lo=*std::min_element(coefficients.begin(),coefficients.end());
    // In contrast to the separate fold proof, an identically zero residual is
    // valid. No negative coefficient is clamped or accepted by an epsilon band.
    if(lo>=0)return true;
    if(inspect(domain)) {sampled_negative=true;return false;}
    if(depth==28) {depth_limited=true;return false;}
    if(work>=max_work) {work_limited=true;return false;}
    const auto stride=degree+1;
    long double curvature_u{},curvature_v{};
    for(unsigned j=0;j<stride;++j)for(unsigned i=1;i<degree;++i) {
      curvature_u=std::max(curvature_u,std::abs(coefficients[j*stride+i-1]-2*coefficients[j*stride+i]+coefficients[j*stride+i+1]));
      curvature_v=std::max(curvature_v,std::abs(coefficients[(i-1)*stride+j]-2*coefficients[i*stride+j]+coefficients[(i+1)*stride+j]));
    }
    // Spend depth on the axis with the larger remaining Bernstein curvature.
    // A nearly one-dimensional contact should not waste half its depth budget.
    const bool horizontal=curvature_u==curvature_v?depth%2==0:curvature_u>curvature_v;
    std::vector<long double> left(coefficients.size()),right(coefficients.size()),line(stride);
    for(unsigned j=0;j<stride;++j) {
      for(unsigned i=0;i<stride;++i)line[i]=coefficients[horizontal?j*stride+i:i*stride+j];
      auto halves=split<long double>(line,.5);
      for(unsigned i=0;i<stride;++i) {
        const auto at=horizontal?j*stride+i:i*stride+j;
        left[at]=halves.first[i];right[at]=halves.second[i];
      }
    }
    auto first=domain,second=domain;
    if(horizontal) {first.width*=.5;second.width=first.width;second.x+=first.width;}
    else {first.height*=.5;second.height=first.height;second.y+=first.height;}
    // Deterministic worst-bound-first traversal gives an actual violation when
    // sampled, or the smallest sampled residual if the bounded proof is unsure.
    if(*std::min_element(right.begin(),right.end())<*std::min_element(left.begin(),left.end())) {
      left.swap(right);std::swap(first,second);
    }
    return certify(left,depth+1,first)&&certify(right,depth+1,second);
  }
  void polish_witness(const std::vector<long double>& coefficients) {
    // Called only after the proof has failed. Failure flags and its result are
    // immutable here; a coefficient bound only orders this witness search.
    if(work>=max_work||!sampled_negative||!std::isfinite(witness_value)||witness_value>=0)return;
    const auto stop=work+std::min<std::size_t>(32,max_work-work);
    const auto charge=[&] {if(work>=stop)return false;++work;return true;};
    const auto value_at=[&](Point uv) {
      const auto sample=patch.sample_in_frame(uv.x,uv.y);
      const long double u=uv.x,v=uv.y;
      return frame_factor*accurate_cross(sample.du,sample.dv)-margin*(std::min(u,1-u)+std::min(v,1-v));
    };
    // Every seed check, jet, scalar sample, surface trial and fallback cell is
    // charged before evaluation, including rejected or rounded-to-seed trials.
    if(!charge())return;
    const auto verified=value_at(witness);
    if(!std::isfinite(verified)||verified>=0)return;
    collector.observe(witness,verified);
    long double best=std::min(witness_value,verified);
    const auto global=[&](double u,double v) {
      return Point{std::lerp(patch.u0,patch.u1,u),std::lerp(patch.v0,patch.v1,v)};
    };
    const auto trial=[&](long double u,long double v) {
      if(!charge())return false;
      const auto uv=global(static_cast<double>(std::clamp(u,0.L,1.L)),static_cast<double>(std::clamp(v,0.L,1.L)));
      if(uv.x==witness.x&&uv.y==witness.y)return false;
      const auto measured=value_at(uv);
      collector.observe(uv,measured);
      if(!std::isfinite(measured)||measured>=0||measured>=best)return false;
      best=measured;minimum=measured;witness=uv;witness_value=measured;return true;
    };
    // Spend at most half the remaining allowance locally, leaving the existing
    // dyadic search available for other basins or unsuccessful Newton steps.
    const auto local_stop=work+(stop-work)/2;
    while(work+1<local_stop) {
      if(!charge())break;
      // Match sample_in_frame's effective coordinates after global UV rounding.
      const double x=std::clamp((witness.x-patch.u0)/(patch.u1-patch.u0),0.,1.);
      const double y=std::clamp((witness.y-patch.v0)/(patch.v1-patch.v0),0.,1.);
      const auto jet=residual_jet(coefficients,degree,x,y);
      long double scale{};bool finite=true;
      for(const auto value:{jet.u,jet.v,jet.uu,jet.uv,jet.vv}) {
        finite&=std::isfinite(value);scale=std::max(scale,std::abs(value));
      }
      if(!finite||scale==0)break;
      const auto gu=jet.u/scale,gv=jet.v/scale,a=jet.uu/scale,b=jet.uv/scale,c=jet.vv/scale;
      const bool free_u=!((x==0&&gu>=0)||(x==1&&gu<=0)),free_v=!((y==0&&gv>=0)||(y==1&&gv<=0));
      long double du{},dv{};bool newton=false;
      if(free_u&&free_v) {
        const auto determinant=a*c-b*b;
        if(a>0&&c>0&&determinant>0) {du=(b*gv-c*gu)/determinant;dv=(b*gu-a*gv)/determinant;newton=true;}
      } else if(free_u&&a>0) {du=-gu/a;newton=true;}
      else if(free_v&&c>0) {dv=-gv/c;newton=true;}
      newton=newton&&std::isfinite(du)&&std::isfinite(dv);
      if(newton) {
        du=std::clamp(x+du,0.L,1.L)-x;dv=std::clamp(y+dv,0.L,1.L)-y;
        newton=gu*du+gv*dv<0;
      }
      if(!newton) {
        const auto pu=free_u?gu:0.L,pv=free_v?gv:0.L;
        const auto norm=std::max(std::abs(pu),std::abs(pv));
        if(norm==0)break;
        du=std::clamp(x-pu/norm,0.L,1.L)-x;dv=std::clamp(y-pv/norm,0.L,1.L)-y;
        if(!(gu*du+gv*dv<0))break;
      }
      bool accepted=false;
      for(long double step=1;work<local_stop;step*=.5L) {
        if(trial(x+step*du,y+step*dv)) {accepted=true;break;}
      }
      if(!accepted)break;
    }
    if(work>=stop)return;
    struct Cell {
      std::vector<long double> coefficients;
      Rect domain;
      unsigned depth;
      long double lower;
    };
    std::vector<Cell> pending;pending.reserve(33);
    pending.push_back({coefficients,{0,0,1,1},0,-std::numeric_limits<long double>::infinity()});
    const auto stride=degree+1;
    while(!pending.empty()&&charge()) {
      // Stable insertion order breaks equal-bound ties: first child, then second.
      const auto next=std::min_element(pending.begin(),pending.end(),[](const Cell& a,const Cell& b){return a.lower<b.lower;});
      auto cell=std::move(*next);pending.erase(next);
      cell.lower=*std::min_element(cell.coefficients.begin(),cell.coefficients.end());
      if(!std::isfinite(cell.lower)||cell.lower>=best)break;
      for(unsigned y=0;y<3;++y)for(unsigned x=0;x<3;++x) {
        if(!charge())return;
        const auto value=residual_value(cell.coefficients,degree,x*.5,y*.5);
        if(!std::isfinite(value)||value>=best)continue;
        trial(cell.domain.x+cell.domain.width*x*.5,cell.domain.y+cell.domain.height*y*.5);
      }
      if(cell.depth==28||work>=stop)continue;
      const auto lo_uv=global(cell.domain.x,cell.domain.y);
      const auto hi_uv=global(cell.domain.x+cell.domain.width,cell.domain.y+cell.domain.height);
      const auto mid_uv=global(cell.domain.x+cell.domain.width*.5,cell.domain.y+cell.domain.height*.5);
      const bool can_u=mid_uv.x>lo_uv.x&&mid_uv.x<hi_uv.x,can_v=mid_uv.y>lo_uv.y&&mid_uv.y<hi_uv.y;
      if(!can_u&&!can_v)continue;
      long double curvature_u{},curvature_v{};
      for(unsigned j=0;j<stride;++j)for(unsigned i=1;i<degree;++i) {
        curvature_u=std::max(curvature_u,std::abs(cell.coefficients[j*stride+i-1]-2*cell.coefficients[j*stride+i]+cell.coefficients[j*stride+i+1]));
        curvature_v=std::max(curvature_v,std::abs(cell.coefficients[(i-1)*stride+j]-2*cell.coefficients[i*stride+j]+cell.coefficients[(i+1)*stride+j]));
      }
      const bool horizontal=can_u&&(!can_v||(curvature_u==curvature_v?cell.depth%2==0:curvature_u>curvature_v));
      std::vector<long double> left(cell.coefficients.size()),right(cell.coefficients.size()),line(stride);
      for(unsigned j=0;j<stride;++j) {
        for(unsigned i=0;i<stride;++i)line[i]=cell.coefficients[horizontal?j*stride+i:i*stride+j];
        auto halves=split<long double>(line,.5);
        for(unsigned i=0;i<stride;++i) {
          const auto at=horizontal?j*stride+i:i*stride+j;
          left[at]=halves.first[i];right[at]=halves.second[i];
        }
      }
      auto first=cell.domain,second=cell.domain;
      if(horizontal) {first.width*=.5;second.width=first.width;second.x+=first.width;}
      else {first.height*=.5;second.height=first.height;second.y+=first.height;}
      const auto lower_first=*std::min_element(left.begin(),left.end()),lower_second=*std::min_element(right.begin(),right.end());
      if(std::isfinite(lower_first)&&lower_first<best)pending.push_back({std::move(left),first,cell.depth+1,lower_first});
      if(std::isfinite(lower_second)&&lower_second<best)pending.push_back({std::move(right),second,cell.depth+1,lower_second});
    }
  }
};
} // namespace
void SurfacePatch::set_corner_frame(unsigned corner,Point tangent,double u_speed,double v_speed) noexcept {
  const double squared=dot(tangent,tangent);
  if(!(squared>0)||!std::isfinite(squared))return;
  derivative_tangent=tangent;
  const auto n=degree,count=n*(n+1);
  for(unsigned i=0;i<count;++i) {
    du_controls[i]=derivative_to_frame(tangent,du_controls[i]);
    dv_controls[i]=derivative_to_frame(tangent,dv_controls[i]);
  }
  const std::array<unsigned,4> u_corner{0,n-1,n*(n+1)-1,n*n},v_corner{0,n,n*(n+1)-1,n*n-1};
  // Construct the shared analytic jets in the stored representation. They are
  // evaluated hereafter by sample(), not substituted only during the proof.
  du_controls[u_corner[corner]]={u_speed,0};dv_controls[v_corner[corner]]={v_speed,0};
  smooth_corners=1U<<corner;
}
SurfaceSample SurfacePatch::sample_in_frame(double u,double v) const noexcept {
  const double x=std::clamp((u-u0)/(u1-u0),0.,1.),y=std::clamp((v-v0)/(v1-v0),0.,1.);
  const auto bx=basis(degree,x),by=basis(degree,y),dx=basis(degree-1,x),dy=basis(degree-1,y);
  SurfaceSample result{};const auto stride=degree+1;
  for(unsigned j=0;j<=degree;++j)for(unsigned i=0;i<=degree;++i) {
    const auto point=controls[j*stride+i];
    result.point=add(result.point,mul(point,bx[i]*by[j]));
    if(i<degree)result.du=add(result.du,mul(du_controls[j*degree+i],dx[i]*by[j]));
    if(j<degree)result.dv=add(result.dv,mul(dv_controls[j*stride+i],bx[i]*dy[j]));
  }
  result.point=add(result.point,origin);
  return result;
}
SurfaceSample SurfacePatch::sample(double u,double v) const noexcept {
  auto result=sample_in_frame(u,v);
  result.du=derivative_from_frame(derivative_tangent,result.du);
  result.dv=derivative_from_frame(derivative_tangent,result.dv);
  return result;
}
Cubic cubic_interval(Cubic curve,double start,double end) noexcept {
  const auto half=[](Cubic c,double t,bool left) {
    const auto a=lerp(c[0],c[1],t),b=lerp(c[1],c[2],t),d=lerp(c[2],c[3],t);
    const auto e=lerp(a,b,t),f=lerp(b,d,t),g=lerp(e,f,t);
    return left?Cubic{c[0],a,e,g}:Cubic{g,f,d,c[3]};
  };
  if(end<1)curve=half(curve,end,true);
  if(start>0)curve=half(curve,start/end,false);
  return curve;
}
void restrict_surface(std::span<const Point> controls,unsigned degree_u,unsigned degree_v,
    double u0,double u1,double v0,double v1,std::span<Point> result) noexcept {
  const unsigned stride=degree_u+1,rows=degree_v+1;
  std::copy(controls.begin(),controls.end(),result.begin());
  for(unsigned j=0;j<rows;++j)interval(result.subspan(j*stride,stride),u0,u1);
  std::array<Point,4> column{};
  for(unsigned i=0;i<stride;++i) {
    for(unsigned j=0;j<rows;++j)column[j]=result[j*stride+i];
    interval(std::span<Point>(column.data(),rows),v0,v1);
    for(unsigned j=0;j<rows;++j)result[j*stride+i]=column[j];
  }
}
SurfacePatch offset_surface(const SurfacePatch& patch,const SurfaceOffset& offset) {
  const auto bubble=[](double a,double b) {return std::array<double,3>{4*a*(1-a),2*(a*(1-b)+b*(1-a)),4*b*(1-b)};};
  const auto u=bubble(patch.u0,patch.u1),v=bubble(patch.v0,patch.v1);
  const auto n=patch.degree;
  auto result=patch;
  if(n!=5) {
    const auto count=n*(n+1);result.degree=5;result.controls=elevate(patch.controls,n,n,5,5);
    const auto du=elevate(std::span<const Point>(patch.du_controls.data(),count),n-1,n,4,5);
    const auto dv=elevate(std::span<const Point>(patch.dv_controls.data(),count),n,n-1,5,4);
    std::copy(du.begin(),du.end(),result.du_controls.begin());std::copy(dv.begin(),dv.end(),result.dv_controls.begin());
  }
  add_product(result.controls,offset.controls,3,3,u,v);
  auto framed=offset;
  for(auto& value:framed.controls)value=derivative_to_frame(patch.derivative_tangent,value);
  for(auto& value:framed.du_controls)value=derivative_to_frame(patch.derivative_tangent,value);
  for(auto& value:framed.dv_controls)value=derivative_to_frame(patch.derivative_tangent,value);
  const std::array<double,2> bubble_u{4*(1-2*patch.u0),4*(1-2*patch.u1)},bubble_v{4*(1-2*patch.v0),4*(1-2*patch.v1)};
  add_product(result.du_controls,framed.controls,3,3,bubble_u,v);add_product(result.du_controls,framed.du_controls,2,3,u,v);
  add_product(result.dv_controls,framed.controls,3,3,u,bubble_v);add_product(result.dv_controls,framed.dv_controls,3,2,u,v);
  // The zero-boundary bubble and both first derivatives vanish at cage corners.
  for(unsigned y=0;y<2;++y)for(unsigned x=0;x<2;++x) {
    const double pu=x?patch.u1:patch.u0,pv=y?patch.v1:patch.v0;
    if((pu==0||pu==1)&&(pv==0||pv==1)) {
      result.du_controls[y*25+x*4]=patch.du_controls[y*n*n+x*(n-1)];
      result.dv_controls[y*24+x*5]=patch.dv_controls[y*(n*n-1)+x*n];
    }
  }
  return result;
}
bool orientation_preserving(const SurfacePatch& patch,Point* witness) {
  if(witness)*witness={(patch.u0+patch.u1)*.5,(patch.v0+patch.v1)*.5};
  const auto n=patch.degree,d=2*n-1;const auto stride=n+1;
  std::vector<Point> du(n*stride),dv(n*stride);double scale{};
  for(unsigned j=0;j<=n;++j)for(unsigned i=0;i<n;++i) {
    auto& value=du[j*n+i];value=patch.du_controls[j*n+i];
    scale=std::max(scale,length(value));
  }
  for(unsigned j=0;j<n;++j)for(unsigned i=0;i<=n;++i) {
    auto& value=dv[j*stride+i];value=patch.dv_controls[j*stride+i];
    scale=std::max(scale,length(value));
  }
  if(!std::isfinite(scale)||scale<=0)return false;
  for(auto& value:du)value=mul(value,1/scale);
  for(auto& value:dv)value=mul(value,1/scale);
  if(!condition_derivatives(du,dv,patch))return false;
  // The derivative control hulls give a cheap, conservative determinant
  // bound for the many small patches of a dense outline. Uncertain patches
  // retain the full Bernstein-product/subdivision certificate below.
  const auto bounds=[](const auto& values) {
    std::array<double,4> b{values[0].x,values[0].x,values[0].y,values[0].y};
    for(const auto p:values) {b[0]=std::min(b[0],p.x);b[1]=std::max(b[1],p.x);b[2]=std::min(b[2],p.y);b[3]=std::max(b[3],p.y);}
    return b;
  };
  const auto a=bounds(du),b=bounds(dv);
  const auto product=[](double x0,double x1,double y0,double y1) {
    const std::array<double,4> values{x0*y0,x0*y1,x1*y0,x1*y1};
    const auto [lo,hi]=std::minmax_element(values.begin(),values.end());return std::pair{*lo,*hi};
  };
  const double lower=product(a[0],a[1],b[2],b[3]).first-product(a[2],a[3],b[0],b[1]).second;
  if(lower>128*std::numeric_limits<double>::epsilon())return true;
  std::vector<double> weights(n*stride);
  for(unsigned i=0;i<n;++i)for(unsigned x=0;x<=n;++x)weights[i*stride+x]=choose(n-1,i)*choose(n,x)/choose(d,i+x);
  std::vector<double> determinant((d+1)*(d+1));
  for(unsigned j=0;j<=n;++j)for(unsigned i=0;i<n;++i)
    for(unsigned y=0;y<n;++y)for(unsigned x=0;x<=n;++x) {
      const double weight=weights[i*stride+x]*weights[y*stride+j];
      determinant[(j+y)*(d+1)+i+x]+=weight*cross(du[j*n+i],dv[y*stride+x]);
    }
  std::size_t budget{};Point failure{};const bool result=certify(determinant,d,0,budget,{0,0,1,1},failure);
  if(witness)*witness={std::lerp(patch.u0,patch.u1,failure.x),std::lerp(patch.v0,patch.v1,failure.y)};
  return result;
}
bool has_orientation_margin(const SurfacePatch& patch,double target_scale,double margin,Point* witness,std::size_t* work_used,std::size_t max_work,MarginWitnesses* witnesses) {
  if(witnesses)*witnesses={};
  if(work_used)*work_used=0;
  if(witness)*witness={(patch.u0+patch.u1)*.5,(patch.v0+patch.v1)*.5};
  const auto limit=std::min<std::size_t>(max_work,16384);
  const auto phi=[](Point uv) {
    const long double u=uv.x,v=uv.y;
    return std::min(u,1-u)+std::min(v,1-v);
  };
  // Temporary failure-only diagnostics. Early gates have no sampled residual.
  const auto report=[&](const char* stage,Point original,Point polished,long double original_value,long double polished_value,
                       bool negative,bool depth_limited,bool work_limited,std::size_t proof_work,std::size_t total_work,
                       const char* outcome="retained") {
    if(!vecto::platform::environment_set("VECTO_FIT_WITNESS_PROFILE"))return;
    std::fprintf(stderr,"Fit witness %s residual %.21Lg -> %.21Lg uv %.17g %.17g -> %.17g %.17g patch %.17g %.17g %.17g %.17g negative %d depth %d work-limit %d work %zu+%zu=%zu/%zu outcome %s phi %.21Lg -> %.21Lg\n",
        stage,original_value,polished_value,original.x,original.y,polished.x,polished.y,patch.u0,patch.u1,patch.v0,patch.v1,
        negative,depth_limited,work_limited,proof_work,total_work-proof_work,total_work,limit,outcome,phi(original),phi(polished));
  };
  const auto failed=[&](const char* stage,std::size_t used,bool exhausted=false) {
    const Point uv=witness?*witness:Point{(patch.u0+patch.u1)*.5,(patch.v0+patch.v1)*.5};
    const auto unavailable=std::numeric_limits<long double>::quiet_NaN();
    report(stage,uv,uv,unavailable,unavailable,false,false,exhausted,used,used);
    return false;
  };
  if(limit==0)return failed("budget",0,true);
  const auto half_interval=[](double a,double b) {return a>=0&&b<=1&&a<b&&(b<=.5||a>=.5);};
  if(!std::isfinite(target_scale)||target_scale<=0||!std::isfinite(margin)||margin<0||
      patch.degree==0||patch.degree>5||patch.controls.size()!=(patch.degree+1)*(patch.degree+1)||
      !half_interval(patch.u0,patch.u1)||!half_interval(patch.v0,patch.v1))return failed("input",0);
  MarginWitnessCollector collector{patch,witnesses};
  Point orientation_witness{};
  const bool orientation_ok=orientation_preserving(patch,&orientation_witness);
  if(witness)*witness=orientation_witness;
  if(!orientation_ok&&vecto::platform::environment_set("VECTO_FIT_CORNER_PROFILE"))
    std::fprintf(stderr,"Fit certificate failed orientation gate on %.17g %.17g %.17g %.17g\n",patch.u0,patch.u1,patch.v0,patch.v1);
  long double orientation_value=std::numeric_limits<long double>::quiet_NaN();
  const auto orientation_failed=[&](const char* outcome,std::size_t used) {
    if(work_used)*work_used=used;
    report("orientation",orientation_witness,orientation_witness,orientation_value,orientation_value,
        false,false,used>=limit,used,used,outcome);
    return false;
  };
  const auto tx=static_cast<long double>(patch.derivative_tangent.x)/target_scale;
  const auto ty=static_cast<long double>(patch.derivative_tangent.y)/target_scale;
  const auto frame_factor=tx*tx+ty*ty;
  if(!std::isfinite(frame_factor)||frame_factor<=0)
    return orientation_ok?failed("frame",0):orientation_failed("invalid-frame",0);
  // The saved-witness sample, interval check and Bernstein fallback share the
  // root cell. Charge it even if sampling or coefficient construction fails;
  // certify() accounts for that root once, so do not lower its allowance.
  if(work_used)*work_used=1;
  if(!orientation_ok) {
    const auto sample=patch.sample_in_frame(orientation_witness.x,orientation_witness.y);
    orientation_value=frame_factor*accurate_cross(sample.du,sample.dv)-margin*phi(orientation_witness);
    collector.observe(orientation_witness,orientation_value);
    if(!std::isfinite(orientation_value))return orientation_failed("nonfinite-original",1);
  }
  if(interval_margin(patch,target_scale,margin)) {
    if(!orientation_ok)return orientation_failed("reserve-interval-pass",1);
    if(witness)*witness={(patch.u0+patch.u1)*.5,(patch.v0+patch.v1)*.5};
    return true;
  }
  std::vector<long double> residual;
  if(!margin_coefficients(patch,frame_factor,margin,residual))
    return orientation_ok?failed("coefficients",1):orientation_failed("nonfinite-coefficients",1);
  MarginProof proof{patch,margin,frame_factor,2*patch.degree-1,limit,collector};
  const bool result=proof.certify(residual,0,{0,0,1,1});
  if(!result&&vecto::platform::environment_set("VECTO_FIT_CORNER_PROFILE")) {
    const unsigned d=2*patch.degree-1,stride=d+1;
    for(unsigned y=0;y<2;++y)for(unsigned x=0;x<2;++x) {
      const double u=x?patch.u1:patch.u0,v=y?patch.v1:patch.v0;
      if((u!=0&&u!=1)||(v!=0&&v!=1))continue;
      const unsigned i=x?d:0,j=y?d:0,ni=x?d-1:1,nj=y?d-1:1;
      const auto r=residual[j*stride+i];
      const auto inward_u=d*(residual[j*stride+ni]-r)/(patch.u1-patch.u0);
      const auto inward_v=d*(residual[nj*stride+i]-r)/(patch.v1-patch.v0);
      std::fprintf(stderr,"Fit margin corner %.0f %.0f residual %.21Lg inward slopes %.21Lg %.21Lg negative %d depth %d work-limit %d work %zu witness %.17g %.17g\n",
          u,v,r,inward_u,inward_v,proof.sampled_negative,proof.depth_limited,proof.work_limited,proof.work,proof.witness.x,proof.witness.y);
    }
  }
  const auto proof_work=proof.work;
  if(!result) {
    const auto original=proof.witness;
    const auto original_value=proof.witness_value;
    proof.polish_witness(residual);
    if(orientation_ok)report("margin",original,proof.witness,original_value,proof.witness_value,
        proof.sampled_negative,proof.depth_limited,proof.work_limited,proof_work,proof.work,
        proof.witness_value<original_value?"stronger-witness":"retained");
  }
  if(!orientation_ok) {
    // The candidate value was measured on this same patch during charged proof
    // or polishing work. Reuse it rather than sample after allowance exhaustion.
    const bool exhausted=proof.work>=limit;
    const bool finite=std::isfinite(proof.witness_value);
    const bool stronger=!result&&!exhausted&&finite&&proof.witness_value<0&&proof.witness_value<orientation_value;
    const char* outcome=result?"reserve-pass":exhausted?"exhausted":!finite?"nonfinite-candidate":stronger?"stronger-witness":"non-improvement";
    if(work_used)*work_used=proof.work;
    if(witness)*witness=stronger?proof.witness:orientation_witness;
    report("orientation",orientation_witness,proof.witness,orientation_value,proof.witness_value,
        proof.sampled_negative,proof.depth_limited,proof.work_limited,proof_work,proof.work,outcome);
    return false;
  }
  if(work_used)*work_used=proof.work;
  if(witness)*witness=proof.witness;
  return result;
}
} // namespace vecto::core::fit_detail
