// Scratches, Paper, Stone and Wave mirror scalar_noise_textured.inc (adapted
// from the MIT-licensed noise collection by @Peace and @lumiey, (c) 2026).
// The shader additionally fades subpixel octaves and widens subpixel scratches.
std::string_view noise_textured_source() {
  return R"(
    uniform float scratchWidth;
    uniform float scratchWaviness;
    uniform float scratchDensity;
    uniform float stoneDistortion;
    uniform float waveFrequency;
    uniform float waveFrequencyVariation;
    uniform float waveAngle;
    uniform float waveAngleVariation;
    uniform float wavePhase;
    const float evolutionDiagonal=0.57735026918962576451;
    const float evolutionSkew=-0.21132486540518711775;
    float3 evolutionBasis(float3 p) {
      float xy=p.x+p.y,offset=xy*evolutionSkew,wz=p.z*evolutionDiagonal;
      return float3(p.x+offset+wz,p.y+offset+wz,-xy*evolutionDiagonal+wz);
    }
    float2 evolutionXY(float3 d) {
      return float2(d.x*(1+evolutionSkew)+d.y*evolutionSkew-d.z*evolutionDiagonal,
                    d.x*evolutionSkew+d.y*(1+evolutionSkew)-d.z*evolutionDiagonal);
    }
    // lattice3 Perlin value (x) with its analytic XY derivative (yz).
    float3 gradientNoise3(float3 p) {
      if(tiledNoise)return columnLattice3(p,true);
      float3 q=evolutionBasis(p);int3 cell=int3(floor(q));float3 f=q-float3(cell);
      float3 u=float3(fadeValue(f.x),fadeValue(f.y),fadeValue(f.z));
      float3 du=30*f*f*(f-1)*(f-1);
      float value=0;float3 d=float3(0);
      for(int k=0;k<2;++k)for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
        float3 o=float3(i,j,k);float3 g=gradient3(cell+int3(i,j,k));
        float n=dot(g,f-o)/1.5;
        float3 w=mix(1-u,u,o),s=mix(-du,du,o);float weight=w.x*w.y*w.z;
        value+=n*weight;
        d+=g/1.5*weight+n*float3(s.x*w.y*w.z,w.x*s.y*w.z,w.x*w.y*s.z);
      }
      return float3(value,evolutionXY(d));
    }
    float octaveCoverage(float detail) {return 1-smoothstep(0.35,0.75,detail);}
    float paperNoise(float3 p,float footprint) {
      float paperGain=0.6+0.4*gain,total=0,amplitude=1,frequency=1;float2 s=float2(0);
      for(int octave=0;octave<8;++octave) {
        if(float(octave)>=octaves)break;
        float coverage=octaveCoverage(footprint*frequency);float2 v=float2(0.5);
        octaveLattice(frequency);
        if(coverage>0)v=mix(v,clamp(gradientNoise3(p*frequency).yz*0.5+0.5,0,1),coverage);
        s+=amplitude*v;total+=amplitude;amplitude*=paperGain;frequency*=2;
      }
      return 1.4142135623730951*length(s)/total-1;
    }
    float stoneNoise(float3 p,float footprint) {
      float2 offset=float2(0);float amplitude=1,frequency=1;
      for(int octave=0;octave<8;++octave) {
        if(float(octave)>=octaves)break;
        float coverage=octaveCoverage(footprint*frequency);
        octaveLattice(frequency);
        if(coverage>0)offset+=amplitude*coverage*gradientNoise3(p*frequency).yz;
        amplitude*=gain;frequency*=2;
      }
      float3 b=float3(p.xy+offset*stoneDistortion,p.z);
      float total=0,weight=0;amplitude=1;frequency=1;
      for(int octave=0;octave<8;++octave) {
        if(float(octave)>=octaves)break;
        float coverage=octaveCoverage(footprint*frequency);
        octaveLattice(frequency);
        if(coverage>0)total+=amplitude*coverage*gradientNoise3(b*frequency).x;
        weight+=amplitude;amplitude*=gain;frequency*=2;
      }
      return total/weight;
    }
    float scratchCell(float2 local,int3 cell,uint salt,float width) {
      if(unit3(cell,salt^0xa511e9b3u)>=scratchDensity)return 0;
      float angle=6.283185307179586*unit3(cell,salt^0x63d83595u),c=cos(angle),s=sin(angle);
      float shift=2*unit3(cell,salt^0x8cb92ba7u)-1,phase=6.283185307179586*unit3(cell,salt^0x3c6ef372u);
      float x=local.x*c-local.y*s+shift,y=local.y*c+local.x*s+shift;
      float t=clamp(abs(x-cos(phase+y*1.57)*scratchWaviness)/width,0,1);
      return (1-t*t*(3-2*t))*clamp(y*0.5+0.5,0,1);
    }
    float scratchesNoise(float3 p,bool volume,float footprint) {
      float result=0,amplitude=1,scale=1;
      for(int octave=0;octave<8;++octave) {
        if(float(octave)>=octaves)break;
        float2 q=p.xy*scale;float width=2*scratchWidth,blur=3*footprint*scale;
        for(int layer=0;layer<8;++layer) {
          if(tiledNoise) {
            // Seamless layers turn by quarter turns and grow by whole factors
            // instead of the shear below, so every layer's cells repeat with the tile.
            float factor=layer<3?1.0:layer<5?2.0:layer<7?3.0:4.0;
            float2 r=p.xy*scale*factor;
            int turn=layer-4*(layer/4);
            r=turn==1?float2(-r.y,r.x):turn==2?-r:turn==3?float2(r.y,-r.x):r;
            q=r+float2(0.6180339887498949,0.3819660112501051)*(3.7*float(layer));
            width=2*scratchWidth*factor;blur=3*footprint*scale*factor;
            int4 lattice=tileLattice*int(scale*factor+0.5);
            wrapLattice=turn==1||turn==3?int4(lattice.y,lattice.x,-lattice.w,-lattice.z):lattice;
          }
          // Subpixel scratches widen to the pixel footprint with conserved energy.
          float soft=max(width,blur),energy=amplitude*width/soft;
          uint salt=0x2c1b3c6du*uint(layer+1)^0x297a2d39u*uint(octave+1);
          float2 corner=floor(q);float2 local=(q-corner)*2-1;int2 ij=int2(corner);
          if(volume) {
            float t=p.z*scale+0.6180339887498949*float(layer)+0.3819660112501051*float(octave);
            float cell=floor(t),rise=sin(1.5707963267948966*(t-cell)),fadeIn=rise*rise;int k=int(cell);
            result=max(result,energy*max(fadeIn*scratchCell(local,int3(ij,k),salt,soft),
              (1-fadeIn)*scratchCell(local,int3(ij,k-1),salt,soft)));
          } else {
            result=max(result,energy*scratchCell(local,int3(ij,0),salt,soft));
          }
          q=float2(q.x+0.7*q.y-12.31,-0.7*q.x+q.y-12.31);
          width*=1.2206555615733703;blur*=1.2206555615733703;
        }
        amplitude*=gain;scale*=2;
      }
      return 2*result-1;
    }
    // Seamless Wave: axis XY cells that wrap with the tile, each corner blending its
    // own W layers (see columnLattice3); waves are measured from the corner.
    float waveColumns(float3 p) {
      int2 cell=int2(floor(p.xy));float2 f=p.xy-float2(cell);
      float2 u=float2(fadeValue(f.x),fadeValue(f.y));
      float base=waveAngle*0.017453292519943295,sum=0,squares=0;
      for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
        int2 c=cell+int2(i,j);float2 w=mix(1-u,u,float2(i,j));
        float z=p.z+columnPhase(c),layer=floor(z),t=fadeValue(z-layer);int k=int(layer);
        for(int m=0;m<2;++m) {
          int3 key=int3(c,k+m);float weight=w.x*w.y*(m==1?t:1-t);
          float angle=base+(2*unit3(key,0x5bd1e995u)-1)*3.141592653589793*waveAngleVariation;
          float frequency=waveFrequency*(1-waveFrequencyVariation*unit3(key,0x27d4eb2fu));
          float2 d=p.xy-float2(c);float along=d.x*cos(angle)+d.y*sin(angle);
          sum+=weight*sin(6.283185307179586*(frequency*along+unit3(key,0x165667b1u)+wavePhase));
          squares+=weight*weight;
        }
      }
      return sum/sqrt(squares);
    }
    float waveOctave(float3 p) {
      if(tiledNoise)return waveColumns(p);
      float3 q=evolutionBasis(p);int3 cell=int3(floor(q));float3 f=q-float3(cell);
      float3 u=float3(fadeValue(f.x),fadeValue(f.y),fadeValue(f.z));
      float base=waveAngle*0.017453292519943295,sum=0,squares=0;
      for(int k=0;k<2;++k)for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
        int3 c=cell+int3(i,j,k);float2 origin=evolutionXY(float3(c));
        float angle=base+(2*unit3(c,0x5bd1e995u)-1)*3.141592653589793*waveAngleVariation;
        float frequency=waveFrequency*(1-waveFrequencyVariation*unit3(c,0x27d4eb2fu));
        float2 d=p.xy-origin;float along=d.x*cos(angle)+d.y*sin(angle);
        float3 w=mix(1-u,u,float3(i,j,k));float weight=w.x*w.y*w.z;
        sum+=weight*sin(6.283185307179586*(frequency*along+unit3(c,0x165667b1u)+wavePhase));
        squares+=weight*weight;
      }
      return sum/sqrt(squares);
    }
    float waveNoise(float3 p,float footprint) {
      float total=0,weight=0,amplitude=1,frequency=1;
      for(int octave=0;octave<8;++octave) {
        if(float(octave)>=octaves)break;
        float coverage=octaveCoverage(footprint*frequency*max(waveFrequency,1.0));
        octaveLattice(frequency);
        if(coverage>0)total+=amplitude*coverage*waveOctave(p*frequency);
        weight+=amplitude;amplitude*=gain;frequency*=2;
      }
      return clamp(total/weight,-1,1);
    }
    float texturedNoise(float3 p,bool volume,float footprint) {
      if(!volume)p.z=0;
      if(family<13.5)return scratchesNoise(p,volume,footprint);
      if(family<14.5)return paperNoise(p,footprint);
      if(family<15.5)return stoneNoise(p,footprint);
      return waveNoise(p,footprint);
    }
  )";
}
