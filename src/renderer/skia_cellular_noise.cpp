#include "skia_cellular_noise.hpp"
namespace vecto::renderer::detail {
std::string_view cellular_noise_source() {
  return R"(
    uniform int seed3;
    // Seamless noise (tiledNoise, set per specialized effect) wraps cell indices
    // on the current octave's period lattice {Px,Py,Sx,Sy}: (Px,Sy) and (Sx,Py).
    // A zero period leaves that axis unwrapped (one axis of a seamless artboard).
    const bool tiledNoise=false;
    int4 wrapLattice=int4(0);
    int floorDivide(int value,int period) {
      return value>=0?value/period:-((period-1-value)/period);
    }
    bool wrapsCells() {return tiledNoise&&(wrapLattice.x>0||wrapLattice.y>0);}
    int2 wrapCell(int2 c) {
      if(!wrapsCells())return c;
      if(wrapLattice.y<=0) {c.x-=floorDivide(c.x,wrapLattice.x)*wrapLattice.x;return c;}
      if(wrapLattice.x<=0) {c.y-=floorDivide(c.y,wrapLattice.y)*wrapLattice.y;return c;}
      int k=floorDivide(c.y,wrapLattice.y);c.y-=k*wrapLattice.y;c.x-=k*wrapLattice.z;
      k=floorDivide(c.x,wrapLattice.x);c.x-=k*wrapLattice.x;c.y-=k*wrapLattice.w;
      k=floorDivide(c.y,wrapLattice.y);c.y-=k*wrapLattice.y;
      return c;
    }
    uint hash3(int3 p,uint salt) {
      p.xy=wrapCell(p.xy);
      uint h=uint(p.x)*0x1f123bb5u ^ uint(p.y)*0x5f356495u ^ uint(seed3) ^ uint(p.z)*0x9e3779b9u ^ salt;
      h=(h^(h>>16))*0x7feb352du;h=(h^(h>>15))*0x846ca68bu;return h^(h>>16);
    }
    float unit3(int3 p,uint salt) {return (float(hash3(p,salt))+0.5)/4294967296.0;}
    float3 feature3(int3 p) {return float3(p)+float3(unit3(p,0x51ed270bu),unit3(p,0x1b873593u),unit3(p,0x68bc21ebu));}
    float3 cellularFeature3(int3 cell,float jitter) {
      if(jitter>=1.0)return feature3(cell);
      return float3(cell)+mix(float3(.5),feature3(cell)-float3(cell),jitter);
    }
    float cellularDistance3(float3 p,float cellularMetric,float minkowskiExponent) {
      float3 a=abs(p);
      if(cellularMetric<0.5)return length(p);
      if(cellularMetric<1.5)return a.x+a.y+a.z;
      if(cellularMetric<2.5)return max(a.x,max(a.y,a.z));
      return pow(pow(a.x,minkowskiExponent)+pow(a.y,minkowskiExponent)+pow(a.z,minkowskiExponent),1.0/minkowskiExponent);
    }
    struct CellularNearest3 { int3 winner; float first; float second; float3 feature; };
    CellularNearest3 cellularNearest3(float3 p,float jitter,float metric,float exponent) {
      int3 cell=int3(floor(p)),winner=int3(0);float first=1e20,second=1e20;float3 feature=float3(0);
      for(int k=-1;k<=1;++k)for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i) {
        int3 q=cell+int3(i,j,k);float3 f=cellularFeature3(q,jitter);float d=cellularDistance3(f-p,metric,exponent);
        if(d<first){second=first;first=d;winner=q;feature=f;}else if(d<second)second=d;
      }
      // Every metric is at least the largest axis offset, so only features
      // within F2 per axis can still change F1/F2; usually no outer cells.
      int3 lo=int3(max(floor(p-second),float3(cell)-3)),hi=int3(min(floor(p+second),float3(cell)+3));
      for(int k=lo.z;k<=hi.z;++k)for(int j=lo.y;j<=hi.y;++j)for(int i=lo.x;i<=hi.x;++i) {
        int3 q=int3(i,j,k),o=q-cell;if(o.x>=-1&&o.x<=1&&o.y>=-1&&o.y<=1&&o.z>=-1&&o.z<=1)continue;
        float3 f=cellularFeature3(q,jitter);float d=cellularDistance3(f-p,metric,exponent);
        if(d<first){second=first;first=d;winner=q;feature=f;}else if(d<second)second=d;
      }
      return CellularNearest3(winner,first,second,feature);
    }
  )";
}
}
