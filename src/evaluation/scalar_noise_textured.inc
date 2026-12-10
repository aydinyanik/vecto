// Scratches, Paper and Stone adapt the noise collection by @Peace and @lumiey
// (Copyright (c) 2026, MIT License, https://opensource.org/licenses/MIT); Wave
// adapts its blended plane-wave "gabor12". All four are rebuilt on the shared
// integer hashes with W as a genuine third axis, so Evolution changes the signal
// continuously. Mirrors skia_noise_textured.inc.
bool textured_noise_family(ScalarNoiseFamily family) {
  return family==ScalarNoiseFamily::scratches||family==ScalarNoiseFamily::paper||
    family==ScalarNoiseFamily::stone||family==ScalarNoiseFamily::wave;
}
constexpr double kEvolutionDiagonal=0.57735026918962576451,kEvolutionSkew=-0.21132486540518711775;
// lattice3's orthonormal Evolution basis: W crosses lattice layers diagonally,
// so no XY region pauses or pulses in step at integer W.
Noise3 evolution_basis(Noise3 p) {
  const double xy=p.x+p.y,offset=xy*kEvolutionSkew,wz=p.z*kEvolutionDiagonal;
  return {p.x+offset+wz,p.y+offset+wz,-xy*kEvolutionDiagonal+wz};
}
// XY of a basis-space point (the transpose is the inverse).
Point evolution_origin(Noise3 q) {
  return {q.x*(1+kEvolutionSkew)+q.y*kEvolutionSkew-q.z*kEvolutionDiagonal,
          q.x*kEvolutionSkew+q.y*(1+kEvolutionSkew)-q.z*kEvolutionDiagonal};
}
struct NoiseGradient { double value{},dx{},dy{}; };
// lattice3 Perlin value with its analytic XY derivative.
NoiseGradient gradient_noise3(Noise3 p,int seed) {
  const auto q=evolution_basis(p);
  const int x=int(std::floor(q.x)),y=int(std::floor(q.y)),z=int(std::floor(q.z));
  const Noise3 f{q.x-x,q.y-y,q.z-z};
  const Noise3 u{fade(f.x),fade(f.y),fade(f.z)};
  const auto slope=[](double t){return 30*t*t*(t-1)*(t-1);};
  const Noise3 du{slope(f.x),slope(f.y),slope(f.z)};
  double value{};Noise3 d{};
  for(int k=0;k<2;++k)for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
    const auto g=gradient3(x+i,y+j,z+k,seed);
    const double n=dot3(g,{f.x-i,f.y-j,f.z-k})/1.5;
    const double wx=i?u.x:1-u.x,wy=j?u.y:1-u.y,wz=k?u.z:1-u.z;
    const double sx=i?du.x:-du.x,sy=j?du.y:-du.y,sz=k?du.z:-du.z;
    value+=n*wx*wy*wz;
    d.x+=g.x/1.5*wx*wy*wz+n*sx*wy*wz;
    d.y+=g.y/1.5*wx*wy*wz+n*wx*sy*wz;
    d.z+=g.z/1.5*wx*wy*wz+n*wx*wy*sz;
  }
  return {value,d.x*(1+kEvolutionSkew)+d.y*kEvolutionSkew-d.z*kEvolutionDiagonal,
          d.x*kEvolutionSkew+d.y*(1+kEvolutionSkew)-d.z*kEvolutionDiagonal};
}
Noise3 octave_point(Noise3 p,double scale){return {p.x*scale,p.y*scale,p.z*scale};}
// Fibrous slope magnitude: higher Roughness keeps more fine fibres (gain .6-1).
double paper_noise(Noise3 p,const ScalarNoiseSettings& n,int seed) {
  const double gain=.6+.4*n.roughness;double sx{},sy{},total{},amplitude=1;
  for(std::uint32_t octave=0;octave<n.octaves;++octave) {
    const auto g=gradient_noise3(octave_point(p,std::ldexp(1.0,int(octave))),seed);
    sx+=amplitude*clamp(g.dx*.5+.5,0,1);sy+=amplitude*clamp(g.dy*.5+.5,0,1);
    total+=amplitude;amplitude*=gain;
  }
  return std::sqrt(2.0)*std::hypot(sx,sy)/total-1;
}
// fBm displaced along the summed slope of its own octaves.
double stone_noise(Noise3 p,const ScalarNoiseSettings& n,int seed) {
  double ox{},oy{},amplitude=1;
  for(std::uint32_t octave=0;octave<n.octaves;++octave) {
    const auto g=gradient_noise3(octave_point(p,std::ldexp(1.0,int(octave))),seed);
    ox+=amplitude*g.dx;oy+=amplitude*g.dy;amplitude*=n.roughness;
  }
  const Noise3 b{p.x+ox*n.stone_distortion,p.y+oy*n.stone_distortion,p.z};
  double total{},weight{};amplitude=1;
  for(std::uint32_t octave=0;octave<n.octaves;++octave) {
    total+=amplitude*gradient_noise3(octave_point(b,std::ldexp(1.0,int(octave))),seed).value;
    weight+=amplitude;amplitude*=n.roughness;
  }
  return total/weight;
}
constexpr int kScratchLayers=8;
const double kScratchLayerScale=std::sqrt(1.49);
// One tapered scratch per (cell, W lifetime); local is the cell position in [-1,1].
double scratch_cell(Point local,int i,int j,int k,unsigned salt,int seed,double width,const ScalarNoiseSettings& n) {
  if(unit3(i,j,k,seed,salt^0xa511e9b3u)>=n.scratch_density)return 0;
  const double angle=kTwoPi*unit3(i,j,k,seed,salt^0x63d83595u),c=std::cos(angle),s=std::sin(angle);
  const double shift=2*unit3(i,j,k,seed,salt^0x8cb92ba7u)-1,phase=kTwoPi*unit3(i,j,k,seed,salt^0x3c6ef372u);
  const double x=local.x*c-local.y*s+shift,y=local.y*c+local.x*s+shift;
  const double distance=std::abs(x-std::cos(phase+y*1.57)*n.scratch_waviness);
  const double t=clamp(distance/width,0,1);
  return (1-t*t*(3-2*t))*clamp(y*.5+.5,0,1);
}
// Max-combined rotated layers per octave. Each scratch lives for two W units,
// fading in and out with sin^2 weights that sum to one; per-layer W phases keep
// layers from changing in step.
double scratches_noise(Noise3 p,const ScalarNoiseSettings& n,int seed,bool volume) {
  double result{},amplitude=1;
  for(std::uint32_t octave=0;octave<n.octaves;++octave) {
    const double scale=std::ldexp(1.0,int(octave));
    Point q{p.x*scale,p.y*scale};double width=2*n.scratch_width;
    for(int layer=0;layer<kScratchLayers;++layer) {
      if(std::max(std::abs(q.x),std::abs(q.y))<kMaxLattice-4) {
        const unsigned salt=0x2c1b3c6du*unsigned(layer+1)^0x297a2d39u*(octave+1);
        const double cx=std::floor(q.x),cy=std::floor(q.y);
        const Point local{(q.x-cx)*2-1,(q.y-cy)*2-1};
        const int i=int(cx),j=int(cy);
        if(volume) {
          const double t=p.z*scale+0.6180339887498949*layer+0.3819660112501051*octave;
          const double cell=std::floor(t),fade_in=std::pow(std::sin(kPi/2*(t-cell)),2);
          const int k=int(cell);
          result=std::max({result,amplitude*fade_in*scratch_cell(local,i,j,k,salt,seed,width,n),
            amplitude*(1-fade_in)*scratch_cell(local,i,j,k-1,salt,seed,width,n)});
        } else {
          result=std::max(result,amplitude*scratch_cell(local,i,j,0,salt,seed,width,n));
        }
      }
      q={q.x+.7*q.y-12.31,-.7*q.x+q.y-12.31};width*=kScratchLayerScale;
    }
    amplitude*=n.roughness;
  }
  return 2*result-1;
}
// Per-corner plane waves of random direction and wavelength, blended through
// the W lattice. Dividing by the RMS weight keeps contrast even between corners.
double wave_octave(Noise3 p,const ScalarNoiseSettings& n,int seed) {
  const auto q=evolution_basis(p);
  const int x=int(std::floor(q.x)),y=int(std::floor(q.y)),z=int(std::floor(q.z));
  const Noise3 u{fade(q.x-x),fade(q.y-y),fade(q.z-z)};
  const double base=std::remainder(n.wave_angle,360.0)*kPi/180,phase=std::remainder(n.wave_phase,1.0);
  double sum{},squares{};
  for(int k=0;k<2;++k)for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
    const auto origin=evolution_origin({double(x+i),double(y+j),double(z+k)});
    const double angle=base+(2*unit3(x+i,y+j,z+k,seed,0x5bd1e995u)-1)*kPi*n.wave_angle_variation;
    const double frequency=n.wave_frequency*(1-n.wave_frequency_variation*unit3(x+i,y+j,z+k,seed,0x27d4eb2fu));
    const double along=(p.x-origin.x)*std::cos(angle)+(p.y-origin.y)*std::sin(angle);
    const double weight=(i?u.x:1-u.x)*(j?u.y:1-u.y)*(k?u.z:1-u.z);
    sum+=weight*std::sin(kTwoPi*(frequency*along+unit3(x+i,y+j,z+k,seed,0x165667b1u)+phase));
    squares+=weight*weight;
  }
  return sum/std::sqrt(squares);
}
double wave_noise(Noise3 p,const ScalarNoiseSettings& n,int seed) {
  double total{},weight{},amplitude=1;
  for(std::uint32_t octave=0;octave<n.octaves;++octave) {
    total+=amplitude*wave_octave(octave_point(p,std::ldexp(1.0,int(octave))),n,seed);
    weight+=amplitude;amplitude*=n.roughness;
  }
  return clamp(total/weight,-1,1);
}
double textured_noise(Noise3 p,const ScalarNoiseSettings& n,int seed,bool volume) {
  if(!volume)p.z=0;
  // Octaves scale the lattice by up to 128 (scratch layers by about 5 more).
  if(std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})*256>kMaxLattice/4)return 0;
  if(n.family==ScalarNoiseFamily::scratches)return scratches_noise(p,n,seed,volume);
  if(n.family==ScalarNoiseFamily::paper)return paper_noise(p,n,seed);
  if(n.family==ScalarNoiseFamily::stone)return stone_noise(p,n,seed);
  return wave_noise(p,n,seed);
}
