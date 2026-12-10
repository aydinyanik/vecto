#include "scalar_noise_textured.inc"
bool single_noise_family(ScalarNoiseFamily family) {
  return family==ScalarNoiseFamily::white||family==ScalarNoiseFamily::box||
    family==ScalarNoiseFamily::sparse||family==ScalarNoiseFamily::ripple||textured_noise_family(family);
}
#include "scalar_noise_phasor.inc"
double box_evolution(double a,double b,double w) {
  const double value=std::lerp(a,b,w),major=std::max(w,1-w),minor=std::min(w,1-w);
  // The signed CDF of two weighted uniform hashes restores a uniform [-1,1]
  // distribution at every W, instead of losing contrast midway through a layer.
  if(std::abs(value)<=major-minor)return value/major;
  const double tail=1-std::abs(value);
  return std::copysign(1-tail*tail/(4*major*minor),value);
}
// New families use the same integer hashes and bounded kernels as skia_noise_extended.inc.
double extended_noise(Noise3 p,const ScalarNoiseSettings& n,int seed,bool volume) {
  if(textured_noise_family(n.family))return textured_noise(p,n,seed,volume);
  if(std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})>kMaxLattice-4)return 0;
  const int x=int(std::floor(p.x)),y=int(std::floor(p.y)),z=volume?int(std::floor(p.z)):0;
  if(n.family==ScalarNoiseFamily::white) {
    const auto bits=[](double v){return std::bit_cast<std::int32_t>(v==0?0.0f:float(v));};
    return 2*unit3(bits(p.x),bits(p.y),volume?bits(p.z):0,seed)-1;
  }
  if(n.family==ScalarNoiseFamily::box) {
    // Preserve each cell's contrast through W before applying spatial softness.
    const double w=volume?p.z-z:0;
    const auto cell=[&](int i,int j) {
      const double value=2*unit3(i,j,z,seed)-1;
      return volume?box_evolution(value,2*unit3(i,j,z+1,seed)-1,w):value;
    };
    if(n.box_softness==0) {
      return cell(x,y);
    }
    const Noise3 q{p.x-.5,p.y-.5,p.z};
    const int bx=int(std::floor(q.x)),by=int(std::floor(q.y));
    const auto blend=[&](double f){return fade(clamp((f-.5)/n.box_softness+.5,0,1));};
    const double u=blend(q.x-bx),v=blend(q.y-by);
    double value{};
    for(int j=0;j<2;++j)for(int i=0;i<2;++i)
      value+=cell(bx+i,by+j)*(i?u:1-u)*(j?v:1-v);
    return value;
  }
  if(n.family==ScalarNoiseFamily::phasor)return phasor_noise(p,n,seed,volume);
  const bool spots=n.family==ScalarNoiseFamily::sparse;
  const int r=spots?1:2;
  double value{},weight_sum{};
  for(int k=volume?z-r:0;k<=(volume?z+r:0);++k)for(int j=y-r;j<=y+r;++j)for(int i=x-r;i<=x+r;++i) {
    auto d=p-feature3(i,j,k,seed);if(!volume)d.z=0;
    if(spots) {
      if(unit3(i,j,k,seed,0x967a889bu)>=n.spot_density)continue;
      const double distance=std::sqrt(dot3(d,d))/n.spot_radius;
      const double edge=n.spot_softness>0?fade(clamp((1-distance)/n.spot_softness,0,1)):(distance<1?1:0);
      value=std::max(value,edge);continue;
    }
    const double distance=std::sqrt(dot3(d,d));if(distance>=2)continue;
    const double weight=std::exp(-n.ripple_damping*distance)*fade(1-distance/2);
    const double phase=kTwoPi*(distance/n.ripple_spacing-std::remainder(n.ripple_phase,1.0));
    value+=weight*std::cos(phase);weight_sum+=weight;
  }
  if(spots)return 2*value-1;
  return weight_sum>1e-12?value/weight_sum:0;
}
