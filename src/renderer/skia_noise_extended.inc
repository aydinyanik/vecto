// Shared integer hashes and bounded kernels mirror scalar_noise_extended.inc.
std::string_view noise_extended_source() {
  return R"(
    float boxEvolution(float a,float b,float w) {
      float value=mix(a,b,w),major=max(w,1-w),minor=min(w,1-w);
      // Signed CDF preserves the uniform cell distribution between W layers.
      if(abs(value)<=major-minor)return value/major;
      float tail=1-abs(value);
      return sign(value)*(1-tail*tail/(4*major*minor));
    }
    float boxCell(int3 cell,bool volume,float w) {
      float value=2*unit3(cell,0u)-1;
      return volume?boxEvolution(value,2*unit3(cell+int3(0,0,1),0u)-1,w):value;
    }
    float extendedNoise(float3 p,bool volume) {
      int3 cell=int3(floor(p));if(!volume)cell.z=0;
      if(family>8.5&&family<9.5) {
        int3 bits=int3(floatBitsToInt(p.x==0?0.0:p.x),floatBitsToInt(p.y==0?0.0:p.y),
          volume?floatBitsToInt(p.z==0?0.0:p.z):0);
        return 2*unit3(bits,0u)-1;
      }
      if(family>9.5&&family<10.5) {
        // Correct each cell's W distribution before authored XY edge smoothing.
        float w=volume?fract(p.z):0;
        if(boxSoftness==0) {
          return boxCell(cell,volume,w);
        }
        float2 q=p.xy-0.5;int3 base=int3(int2(floor(q)),cell.z);
        float2 t=clamp((fract(q)-0.5)/boxSoftness+0.5,0,1);
        float2 u=float2(fadeValue(t.x),fadeValue(t.y));
        float value=0;
        for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
          value+=boxCell(base+int3(i,j,0),volume,w)*(i==1?u.x:1-u.x)*(j==1?u.y:1-u.y);
        }
        return value;
      }
      if(family>7.5&&family<8.5)return phasorNoise(p,volume);
      bool spots=family>10.5&&family<11.5;
      int r=spots?1:2;
      float value=0,weightSum=0;
      for(int k=-2;k<=2;++k)for(int j=-2;j<=2;++j)for(int i=-2;i<=2;++i) {
        if(abs(i)>r||abs(j)>r||(volume?abs(k)>r:k!=0))continue;
        int3 lattice=cell+int3(i,j,k);float3 d=p-feature3(lattice);if(!volume)d.z=0;
        if(spots) {
          if(unit3(lattice,0x967a889bu)>=spotDensity)continue;
          float distance=length(d)/spotRadius;
          float edge=spotSoftness>0?fadeValue(clamp((1-distance)/spotSoftness,0,1)):(distance<1?1.0:0.0);
          value=max(value,edge);continue;
        }
        float distance=length(d);if(distance>=2)continue;
        float weight=exp(-rippleDamping*distance)*fadeValue(1-distance/2);
        float phase=6.283185307179586*(distance/rippleSpacing-ripplePhase);
        value+=weight*cos(phase);weightSum+=weight;
      }
      if(spots)return 2*value-1;
      return weightSum>1e-12?value/weightSum:0;
    }
  )";
}
