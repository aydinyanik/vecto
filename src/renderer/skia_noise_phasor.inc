// Weighting and normalization adapted from Phacelle Noise.
// Copyright (c) 2025 Rune Skovbo Johansen
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Reference: https://www.shadertoy.com/view/t3KczR
std::string_view noise_phasor_source() {
  return R"(
    float phasorNoise(float3 p,bool volume) {
      int3 cell=int3(floor(p));if(!volume)cell.z=0;
      int r=min(int(ceil(3*gaborBandwidth)),3);
      float angle=gaborAngle*0.017453292519943295,c=cos(angle),s=sin(angle);
      float real=0,imag=0,weightSum=0;
      // Weight is zero outside the support ellipse(oid); visit only cells that reach it.
      float reach=kernelReach();float3 e=kernelExtent(c,s);if(!volume)p.z=0;
      int3 lo=int3(max(floor(p-e),float3(cell-int3(r)))),hi=int3(min(floor(p+e),float3(cell+int3(r))));
      if(!volume){lo.z=0;hi.z=0;}
      for(int k=lo.z;k<=hi.z;++k)for(int j=lo.y;j<=hi.y;++j)for(int i=lo.x;i<=hi.x;++i) {
        int3 lattice=int3(i,j,k);
        if(cellGap(lattice,p)>=reach*reach)continue;
        float3 d=p-feature3(lattice);if(!volume)d.z=0;
        float along=c*d.x+s*d.y,across=-s*d.x+c*d.y;
        float radiusSquared=(along*along+across*across*gaborAnisotropy*gaborAnisotropy+d.z*d.z)/
          (gaborBandwidth*gaborBandwidth);
        if(radiusSquared>=9)continue;
        float weight=max(0.0,exp(-0.5*radiusSquared)-exp(-4.5));
        if(weight==0)continue;
        float phase=6.283185307179586*(gaborFrequency*along+unit3(lattice,0x967a889bu)+phasorPhase);
        real+=weight*cos(phase);imag+=weight*sin(phase);weightSum+=weight;
      }
      float denominator=max((1-phasorNormalization)*weightSum,length(float2(real,imag)));
      return denominator>1e-12?real/denominator:0;
    }
  )";
}
