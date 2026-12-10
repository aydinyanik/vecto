// A genuine third lattice coordinate. W changes the signal itself, independently
// of XY placement and seed. Two-dimensional mode retains existing artwork.
struct Noise3 { double x{},y{},z{}; };
Noise3 operator-(Noise3 a,Noise3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
double dot3(Noise3 a,Noise3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
std::uint32_t hash3(int x,int y,int z,int seed,unsigned salt=0) {
  return hash_uint(x,y,seed,static_cast<unsigned>(z)*0x9e3779b9u^salt);
}
double unit3(int x,int y,int z,int seed,unsigned salt=0) {
  return (double(hash3(x,y,z,seed,salt))+.5)/4294967296.0;
}
Noise3 gradient3(int x,int y,int z,int seed) {
  static constexpr Noise3 g[]={{1,1,0},{-1,1,0},{1,-1,0},{-1,-1,0},
    {1,0,1},{-1,0,1},{1,0,-1},{-1,0,-1},{0,1,1},{0,-1,1},{0,1,-1},{0,-1,-1}};
  return g[hash3(x,y,z,seed)%12];
}
double lattice3(Noise3 p,int seed,bool perlin_noise) {
  // Rotate the domain so Evolution crosses the lattice diagonally. Axis-aligned
  // value noise has zero W velocity at every integer across the entire XY slice
  // (and all octaves). This orthonormal basis keeps unit speed and XY scale.
  constexpr double diagonal=0.57735026918962576451;
  const double xy=p.x+p.y,offset=xy*-0.21132486540518711775,wz=p.z*diagonal;
  p={p.x+offset+wz,p.y+offset+wz,-xy*diagonal+wz};
  const int x=int(std::floor(p.x)),y=int(std::floor(p.y)),z=int(std::floor(p.z));
  const Noise3 f{p.x-x,p.y-y,p.z-z};double result{};
  const double u=fade(f.x),v=fade(f.y),w=fade(f.z);
  for(int k=0;k<2;++k)for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
    const auto g=gradient3(x+i,y+j,z+k,seed);
    const double value=perlin_noise?dot3(g,{f.x-i,f.y-j,f.z-k})/1.5:
      2*unit3(x+i,y+j,z+k,seed)-1;
    result+=value*(i?u:1-u)*(j?v:1-v)*(k?w:1-w);
  }
  return clamp(result,-1,1);
}
double simplex3(Noise3 p,int seed) {
  const double skew=(p.x+p.y+p.z)/3;
  const int i=int(std::floor(p.x+skew)),j=int(std::floor(p.y+skew)),k=int(std::floor(p.z+skew));
  const double unskew=(double(i)+j+k)/6;
  const Noise3 p0{p.x-i+unskew,p.y-j+unskew,p.z-k+unskew};
  int i1{},j1{},k1{},i2{},j2{},k2{};
  if(p0.x>=p0.y) {
    if(p0.y>=p0.z){i1=1;i2=1;j2=1;}
    else if(p0.x>=p0.z){i1=1;i2=1;k2=1;}
    else{k1=1;i2=1;k2=1;}
  } else {
    if(p0.y<p0.z){k1=1;j2=1;k2=1;}
    else if(p0.x<p0.z){j1=1;j2=1;k2=1;}
    else{j1=1;i2=1;j2=1;}
  }
  const auto corner=[&](int x,int y,int z,double offset) {
    const Noise3 d{p0.x-x+offset,p0.y-y+offset,p0.z-z+offset};
    const double t=.6-dot3(d,d);return t>0?t*t*t*t*dot3(gradient3(i+x,j+y,k+z,seed),d):0;
  };
  return clamp(32*(corner(0,0,0,0)+corner(i1,j1,k1,1.0/6)+corner(i2,j2,k2,1.0/3)+corner(1,1,1,.5)),-1,1);
}
Noise3 feature3(int x,int y,int z,int seed) {
  return {x+unit3(x,y,z,seed,0x51ed270bu),y+unit3(x,y,z,seed,0x1b873593u),z+unit3(x,y,z,seed,0x68bc21ebu)};
}
// Calls visit(i,j,k,d) with d=p-feature for each cell whose unit box is nearer
// than reach to p. Anisotropic kernels fit inside this isotropic bound, so the
// remaining cells cannot contribute and are rejected before any hashing.
template<class Visit>
void kernel_features(Noise3 p,double reach,CellSpan xs,CellSpan ys,CellSpan zs,bool volume,int seed,Visit visit) {
  const double reach2=reach*reach;
  const auto gap=[](double v,int cell){const double g=std::max({cell-v,0.0,v-cell-1});return g*g;};
  for(int k=zs.low;k<=zs.high;++k) {
    const double gz=volume?gap(p.z,k):0;
    for(int j=ys.low;j<=ys.high;++j) {
      const double gy=gz+gap(p.y,j);if(gy>=reach2)continue;
      for(int i=xs.low;i<=xs.high;++i) {
        if(gy+gap(p.x,i)>=reach2)continue;
        auto d=p-feature3(i,j,k,seed);if(!volume)d.z=0;
        visit(i,j,k,d);
      }
    }
  }
}
double distance3(Noise3 p,const ScalarNoiseSettings& n) {
  const double x=std::abs(p.x),y=std::abs(p.y),z=std::abs(p.z);
  if(n.cellular_metric==ScalarNoiseCellularMetric::manhattan)return x+y+z;
  if(n.cellular_metric==ScalarNoiseCellularMetric::chebyshev)return std::max({x,y,z});
  if(n.cellular_metric==ScalarNoiseCellularMetric::minkowski)
    return std::pow(std::pow(x,n.minkowski_exponent)+std::pow(y,n.minkowski_exponent)+std::pow(z,n.minkowski_exponent),1/n.minkowski_exponent);
  return std::sqrt(dot3(p,p));
}
double cellular3(Noise3 p,const ScalarNoiseSettings& n,int seed) {
  const int x=int(std::floor(p.x)),y=int(std::floor(p.y)),z=int(std::floor(p.z));
  double first=1e30,second=1e30;int wx{},wy{},wz{};Noise3 winner;
  const auto visit=[&](int i,int j,int k) {
    const auto f=feature3(i,j,k,seed);const double d=distance3(f-p,n);
    if(d<first){second=first;first=d;winner=f;wx=i;wy=j;wz=k;}else if(d<second)second=d;
  };
  for(int k=z-1;k<=z+1;++k)for(int j=y-1;j<=y+1;++j)for(int i=x-1;i<=x+1;++i)visit(i,j,k);
  // Each metric is at least the largest axis offset: only features within F2
  // per axis can still change F1/F2, so the outer shell is usually skipped.
  {
    const auto xs=cell_span(p.x,second,x,3),ys=cell_span(p.y,second,y,3),zs=cell_span(p.z,second,z,3);
    for(int k=zs.low;k<=zs.high;++k)for(int j=ys.low;j<=ys.high;++j)for(int i=xs.low;i<=xs.high;++i)
      if(std::abs(i-x)>1||std::abs(j-y)>1||std::abs(k-z)>1)visit(i,j,k);
  }
  const double bound=n.cellular_metric==ScalarNoiseCellularMetric::manhattan?3:
    n.cellular_metric==ScalarNoiseCellularMetric::chebyshev?1:
    n.cellular_metric==ScalarNoiseCellularMetric::minkowski?std::pow(3,1/n.minkowski_exponent):std::sqrt(3.0);
  const double second_bound=2*bound;
  switch(n.cellular_output) {
    case ScalarNoiseCellularOutput::f1:return signed_distance(first,bound);
    case ScalarNoiseCellularOutput::f2:return signed_distance(second,second_bound);
    case ScalarNoiseCellularOutput::f2_minus_f1:return signed_distance(second-first,second_bound);
    case ScalarNoiseCellularOutput::cell_value:return 2*unit3(wx,wy,wz,seed,0x7f4a7c15u)-1;
    case ScalarNoiseCellularOutput::smooth_f1: {
      const double s=n.cellular_smoothness*bound;
      const double correction=s>0?std::pow(std::max(s-(second-first),0.0),2)/(4*s):0;
      return signed_distance(std::max(0.0,first-correction),bound);
    }
    case ScalarNoiseCellularOutput::distance_to_edge: {
      double edge=1e30;const auto a=winner-p;
      const auto visit_edge=[&](int i,int j,int k) {
        if(i==wx&&j==wy&&k==wz)return;
        const auto b=feature3(i,j,k,seed)-p,d=b-a;const double separation=std::sqrt(dot3(d,d));
        if(separation>1e-12)edge=std::min(edge,(dot3(b,b)-dot3(a,a))/(2*separation));
      };
      for(int k=z-1;k<=z+1;++k)for(int j=y-1;j<=y+1;++j)for(int i=x-1;i<=x+1;++i)visit_edge(i,j,k);
      if(edge>0) {
        // A bisector is at least (|b|-|a|)/2 away, so only features nearer
        // than |a| + 2*edge can still shorten the edge distance.
        const double reach=std::sqrt(dot3(a,a))+2*edge;
        const auto xs=cell_span(p.x,reach,x,6),ys=cell_span(p.y,reach,y,6),zs=cell_span(p.z,reach,z,6);
        for(int k=zs.low;k<=zs.high;++k)for(int j=ys.low;j<=ys.high;++j)for(int i=xs.low;i<=xs.high;++i)
          if(std::abs(i-x)>1||std::abs(j-y)>1||std::abs(k-z)>1)visit_edge(i,j,k);
      }
      return signed_distance(std::max(0.0,edge),bound*1.5);
    }
    case ScalarNoiseCellularOutput::n_sphere_radius: {
      double radius=1e30;
      const auto visit_radius=[&](int i,int j,int k) {
        if(i==wx&&j==wy&&k==wz)return;
        radius=std::min(radius,distance3(feature3(i,j,k,seed)-winner,n));
      };
      for(int k=wz-1;k<=wz+1;++k)for(int j=wy-1;j<=wy+1;++j)for(int i=wx-1;i<=wx+1;++i)visit_radius(i,j,k);
      const auto xs=cell_span(winner.x,radius,wx,3),ys=cell_span(winner.y,radius,wy,3),zs=cell_span(winner.z,radius,wz,3);
      for(int k=zs.low;k<=zs.high;++k)for(int j=ys.low;j<=ys.high;++j)for(int i=xs.low;i<=xs.high;++i)
        if(std::abs(i-wx)>1||std::abs(j-wy)>1||std::abs(k-wz)>1)visit_radius(i,j,k);
      return signed_distance(radius*.5,bound);
    }
  }
  return 0;
}
double gabor3(Noise3 p,const ScalarNoiseSettings& n,int seed) {
  const int x=int(std::floor(p.x)),y=int(std::floor(p.y)),z=int(std::floor(p.z)),r=gabor_radius(n);
  const double a=n.gabor_angle*kPi/180,c=std::cos(a),s=std::sin(a);double sum{};
  const auto extent=gabor_extent(n,c,s);const double depth=kGaborSupport*n.gabor_bandwidth*(1+1e-9);
  const auto xs=cell_span(p.x,extent.x,x,r),ys=cell_span(p.y,extent.y,y,r),zs=cell_span(p.z,depth,z,r);
  kernel_features(p,depth,xs,ys,zs,true,seed,[&](int i,int j,int k,Noise3 d) {
    const double along=c*d.x+s*d.y,across=-s*d.x+c*d.y;
    const double length=std::sqrt(along*along+across*across*n.gabor_anisotropy*n.gabor_anisotropy+d.z*d.z)/n.gabor_bandwidth;
    if(length>=3)return;
    const double taper=length<=2.5?1:fade((3-length)/.5);
    sum+=std::exp(-kPi*length*length)*taper*std::cos(kTwoPi*n.gabor_frequency*along+kTwoPi*unit3(i,j,k,seed,0x967a889bu));
  });
  // The 3D Gaussian kernel variance includes the third bandwidth dimension.
  const double variance=std::pow(n.gabor_bandwidth,3)/(4*std::sqrt(2.)*n.gabor_anisotropy);
  return clamp(sum/(3*std::sqrt(variance)),-1,1);
}
#include "scalar_noise_extended.inc"
std::optional<double> signal3(const ScalarNoiseSettings& n,double x,double y,double z,int seed) {
  if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z))return {};
  const double maximum=std::max({std::abs(x),std::abs(y),std::abs(z)});
  if(!std::isfinite(maximum)||maximum*256>kMaxLattice/4)return {};
  if(n.family==ScalarNoiseFamily::cellular)return cellular3({x,y,z},n,seed);
  if(single_noise_family(n.family))return extended_noise({x,y,z},n,seed,true);
  double amplitude=1,scale=1,total{},weight{};
  for(unsigned octave=0;octave<n.octaves;++octave) {
    const Noise3 p{x*scale,y*scale,z*scale};
    double v=n.family==ScalarNoiseFamily::simplex?simplex3(p,seed):
      n.family==ScalarNoiseFamily::gabor?gabor3(p,n,seed):
      n.family==ScalarNoiseFamily::phasor?extended_noise(p,n,seed,true):
      lattice3(p,seed,n.family==ScalarNoiseFamily::perlin);
    if(n.family==ScalarNoiseFamily::turbulence)v=std::abs(v);
    if(n.family==ScalarNoiseFamily::ridged)v=1-std::abs(v);
    total+=v*amplitude;weight+=amplitude;amplitude*=n.roughness;scale*=2;
  }
  if(weight<=0)return {};
  const double value=total/weight;
  return n.family==ScalarNoiseFamily::turbulence||n.family==ScalarNoiseFamily::ridged?2*value-1:value;
}
