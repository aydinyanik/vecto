#include "skia_noise_3d.inc"
#include "skia_noise_phasor.inc"
#include "skia_noise_extended.inc"
#include "skia_noise_textured.inc"
std::string_view noise_material_source(bool scalar_only = false) {
  static constexpr std::string_view source = R"(
      uniform float kind;
      uniform float spread;
      uniform float2 map0;
      uniform float2 map1;
      uniform float2 map2;
      uniform float2 seed;
      uniform float scale;
      uniform float2 noiseOffset;
      uniform float octaves;
      uniform float lacunarity;
      uniform float gain;
      uniform float family;
      uniform float contrast;
      uniform float cellularOutput;
      uniform float cellularMetric;
      uniform float minkowskiExponent;
      uniform float cellularSmoothness;
      uniform float gaborBandwidth;
      uniform float gaborFrequency;
      uniform float gaborAnisotropy;
      uniform float gaborAngle;
      uniform float2 pixelDx;
      uniform float2 pixelDy;
      uniform float phasorNormalization;
      uniform float phasorPhase;
      uniform float boxSoftness;
      uniform float rippleSpacing;
      uniform float rippleDamping;
      uniform float ripplePhase;
      uniform float spotDensity;
      uniform float spotRadius;
      uniform float spotSoftness;
      // Rotation and Scale X/Y as one linear map (scalar_noise_shape): x'=a x+c y, y'=b x+d y.
      uniform float4 noiseShape;
      // Field-driven Offset X/Y, Scale X/Y (xyzw) and Rotation: read per pixel from the
      // control shaders' red channel where the flag is set.
      uniform float4 noiseControlled;
      uniform float noiseControlledRotation;
      uniform float2 noiseScaleXY;  // percent
      uniform float noiseRotation;
      uniform shader noiseOffsetX;
      uniform shader noiseOffsetY;
      uniform shader noiseScaleX;
      uniform shader noiseScaleY;
      uniform shader noiseRotationAt;
      uniform int4 tileLattice;  // Seamless: first octave's period lattice

      // Octaves (and Scratches layers) scale the lattice by a whole factor.
      void octaveLattice(float factor) {
        if(tiledNoise)wrapLattice=tileLattice*int(factor+0.5);
      }

      float hashValue(float2 seedValue, int ix, int iy, float salt) {
        int2 cell=wrapCell(int2(ix,iy));ix=cell.x;iy=cell.y;
        float2 keyedScale=float2(127.1,311.7)+
          fract(seedValue*0.000001)*float2(17.17,29.29);
        float coordinate=dot(float2(float(ix),float(iy)),keyedScale)+
          dot(seedValue,float2(0.000001,0.00000161803398875))+salt;
        return fract(sin(coordinate)*43758.5453123);
      }
      float hashSigned(float2 seedValue, int ix, int iy, float salt) {
        return hashValue(seedValue,ix,iy,salt)*2.0-1.0;
      }
      float fadeValue(float z) { return z*z*z*(z*(z*6.0-15.0)+10.0); }
      float valueNoise(float2 s, float2 p) {
        int2 cell=int2(floor(p)); float2 f=fract(p);
        float upper=mix(hashSigned(s,cell.x,cell.y,0.0),
                        hashSigned(s,cell.x+1,cell.y,0.0),fadeValue(f.x));
        float lower=mix(hashSigned(s,cell.x,cell.y+1,0.0),
                        hashSigned(s,cell.x+1,cell.y+1,0.0),fadeValue(f.x));
        return mix(upper,lower,fadeValue(f.y));
      }
      float gradientDot(float h, float2 delta) {
        float angle=floor(h*16.0)*0.39269908169872414;
        return dot(float2(cos(angle),sin(angle)),delta);
      }
      float perlin(float2 s, float2 p) {
        int2 cell=int2(floor(p)); float2 f=fract(p);
        float b0=mix(gradientDot(hashValue(s,cell.x,cell.y,0.0),f),
                     gradientDot(hashValue(s,cell.x+1,cell.y,0.0),f-float2(1,0)),
                     fadeValue(f.x));
        float b1=mix(gradientDot(hashValue(s,cell.x,cell.y+1,0.0),f-float2(0,1)),
                     gradientDot(hashValue(s,cell.x+1,cell.y+1,0.0),f-float2(1,1)),
                     fadeValue(f.x));
        return clamp(1.4142135623730951*mix(b0,b1,fadeValue(f.y)),-1.0,1.0);
      }
      float simplexContribution(float2 s, int2 cell, float2 delta) {
        float radius=0.5-dot(delta,delta);
        if (radius<=0.0) return 0.0;
        float angle=floor(hashValue(s,cell.x,cell.y,0.0)*16.0)*0.39269908169872414;
        return radius*radius*radius*radius*dot(float2(cos(angle),sin(angle)),delta);
      }
      // Seamless Simplex uses a row lattice: vertex (i,j) sits at (i-j/2, j), so
      // whole-cell periods with an even row count repeat it exactly.
      int2 simplexRowCell(int2 vertex) {
        if(!wrapsCells())return vertex;
        // Doubled coordinates make every vertex position an integer.
        int4 period=wrapLattice;
        wrapLattice=int4(2*period.x,period.y,2*period.z,period.w);
        int2 wrapped=wrapCell(int2(2*vertex.x-vertex.y,vertex.y));
        wrapLattice=period;
        return int2((wrapped.x+wrapped.y)/2,wrapped.y);
      }
      float simplexRows(float2 s, float2 p) {
        float2 uv=float2(p.x+0.5*p.y,p.y);
        int2 base=int2(floor(uv));float2 f=uv-float2(base);
        int2 middle=f.x>f.y?int2(1,0):int2(0,1);
        float total=0.0;
        for (int corner=0;corner<3;corner++) {
          int2 vertex=base+(corner==0?int2(0):corner==1?middle:int2(1));
          float2 delta=p-float2(float(vertex.x)-0.5*float(vertex.y),float(vertex.y));
          float radius=0.8-dot(delta,delta);
          if (radius>0.0) {
            int2 key=simplexRowCell(vertex);
            total+=radius*radius*radius*radius*gradientDot(hashValue(s,key.x,key.y,0.0),delta);
          }
        }
        return clamp(total*10.9,-1.0,1.0);
      }
      float simplex(float2 s, float2 p) {
        if (tiledNoise) return simplexRows(s,p);
        float skew=(p.x+p.y)*0.3660254037844386;
        int2 cell=int2(floor(p+skew));
        float unskew=float(cell.x+cell.y)*0.21132486540518713;
        float2 d0=p-(float2(cell)-unskew);
        int2 step=d0.x>d0.y?int2(1,0):int2(0,1);
        float total=simplexContribution(s,cell,d0)+
          simplexContribution(s,cell+step,d0-float2(step)+0.21132486540518713)+
          simplexContribution(s,cell+int2(1),d0-float2(1)+0.42264973081037427);
        return clamp(total/0.027590205149177916,-1.0,1.0);
      }
      float gabor(float2 s, float2 p) {
        int2 base=int2(floor(p));
        float radians=gaborAngle*0.017453292519943295;
        float cosine=cos(radians), sine=sin(radians), total=0.0;
        for (int y=-2;y<=2;y++) for (int x=-2;x<=2;x++) {
          int2 cell=base+int2(x,y);
          float2 feature=float2(cell)+float2(
            hashValue(s,cell.x,cell.y,19.19),hashValue(s,cell.x,cell.y,73.73));
          float2 delta=p-feature;
          float along=cosine*delta.x+sine*delta.y;
          float across=-sine*delta.x+cosine*delta.y;
          float normalized=length(float2(along/max(gaborBandwidth,0.1),
              across*gaborAnisotropy/max(gaborBandwidth,0.1)));
          if (normalized<3.0) {
            float taper=normalized<=2.5?1.0:fadeValue((3.0-normalized)*2.0);
            float phase=hashValue(s,cell.x,cell.y,41.41)*6.283185307179586;
            total+=exp(-3.141592653589793*normalized*normalized)*taper*
              cos(6.283185307179586*gaborFrequency*along+phase);
          }
        }
        return clamp(total/(1.5*gaborBandwidth/sqrt(gaborAnisotropy)),-1.0,1.0);
      }
      float cellDistance(float2 delta) {
        float2 a=abs(delta);
        if (cellularMetric<0.5) return length(a);
        if (cellularMetric<1.5) return a.x+a.y;
        if (cellularMetric<2.5) return max(a.x,a.y);
        float m=max(a.x,a.y);
        if (m<=0.0) return 0.0;
        return m*pow(pow(a.x/m,minkowskiExponent)+
                     pow(a.y/m,minkowskiExponent),1.0/minkowskiExponent);
      }
      float cellularBound(bool second) {
        if (cellularMetric<0.5) return second?sqrt(5.0):sqrt(2.0);
        if (cellularMetric<1.5) return second?3.0:2.0;
        if (cellularMetric<2.5) return second?2.0:1.0;
        return second?pow(pow(2.0,minkowskiExponent)+1.0,
                          1.0/minkowskiExponent):pow(2.0,1.0/minkowskiExponent);
      }
      float signedDistance(float value,float bound) {
        return 2.0*clamp(value/max(bound,0.000001),0.0,1.0)-1.0;
      }
      float cellular(float2 p) {
        int2 base=int2(floor(p));
        float first=1e30, second=1e30; int2 winner=base; float2 winnerFeature=float2(base);
        // The 3x3 block first; every metric is at least the largest axis
        // offset, so only outer features within F2 per axis can matter.
        int2 lo=base-int2(1), hi=base+int2(1);
        for (int pass=0;pass<2;pass++) {
          for (int y=lo.y;y<=hi.y;y++) for (int x=lo.x;x<=hi.x;x++) {
            int2 cell=int2(x,y);
            if (pass==1&&abs(x-base.x)<=1&&abs(y-base.y)<=1) continue;
            float2 feature=float2(cell)+float2(
              hashValue(seed,cell.x,cell.y,19.19),hashValue(seed,cell.x,cell.y,73.73));
            float distance=cellDistance(feature-p);
            if (distance<first) {
              second=first; first=distance; winner=cell; winnerFeature=feature;
            } else if (distance<second) second=distance;
          }
          lo=int2(max(floor(p-second),float2(base-int2(2))));
          hi=int2(min(floor(p+second),float2(base+int2(2))));
        }
        float firstBound=cellularBound(false), secondBound=cellularBound(true);
        if (cellularOutput<0.5) return signedDistance(first,firstBound);
        if (cellularOutput<1.5) return signedDistance(second,secondBound);
        if (cellularOutput<2.5) return signedDistance(second-first,secondBound);
        if (cellularOutput<3.5) {
          float smoothing=cellularSmoothness*firstBound;
          float correction=smoothing>0.0?
            pow(max(smoothing-(second-first),0.0),2.0)/(4.0*smoothing):0.0;
          return signedDistance(max(0.0,first-correction),firstBound);
        }
        if (cellularOutput<4.5)
          return hashSigned(seed,winner.x,winner.y,97.97);
        if (cellularOutput<5.5) {
          float2 winnerDelta=winnerFeature-p;
          float winnerSquared=dot(winnerDelta,winnerDelta), edge=1e30;
          // A bisector is at least (|b|-|a|)/2 away: after the 3x3 block only
          // features nearer than |a|+2*edge can still shorten it.
          lo=base-int2(1); hi=base+int2(1);
          for (int pass=0;pass<2;pass++) {
            if (pass==1) {
              if (edge<=0.0) break;
              float reach=sqrt(winnerSquared)+2.0*edge;
              lo=int2(max(floor(p-reach),float2(base-int2(2))));
              hi=int2(min(floor(p+reach),float2(base+int2(2))));
            }
            for (int y=lo.y;y<=hi.y;y++) for (int x=lo.x;x<=hi.x;x++) {
              int2 cell=int2(x,y);
              if (pass==1&&abs(x-base.x)<=1&&abs(y-base.y)<=1) continue;
              if (cell.x!=winner.x||cell.y!=winner.y) {
                float2 feature=float2(cell)+float2(
                  hashValue(seed,cell.x,cell.y,19.19),hashValue(seed,cell.x,cell.y,73.73));
                float2 delta=feature-p; float separation=length(feature-winnerFeature);
                if (separation>0.000001)
                  edge=min(edge,(dot(delta,delta)-winnerSquared)/(2.0*separation));
              }
            }
          }
          return signedDistance(max(0.0,edge),1.8251407699364424);
        }
        float neighbor=1e30;
        lo=winner-int2(1); hi=winner+int2(1);
        for (int pass=0;pass<2;pass++) {
          if (pass==1) {
            lo=int2(max(floor(winnerFeature-neighbor),float2(winner-int2(2))));
            hi=int2(min(floor(winnerFeature+neighbor),float2(winner+int2(2))));
          }
          for (int y=lo.y;y<=hi.y;y++) for (int x=lo.x;x<=hi.x;x++) {
            int2 cell=int2(x,y);
            if (pass==1&&abs(x-winner.x)<=1&&abs(y-winner.y)<=1) continue;
            if (cell.x!=winner.x||cell.y!=winner.y) {
              float2 feature=float2(cell)+float2(
                hashValue(seed,cell.x,cell.y,19.19),hashValue(seed,cell.x,cell.y,73.73));
              neighbor=min(neighbor,cellDistance(feature-winnerFeature));
            }
          }
        }
        return signedDistance(neighbor*0.5,secondBound*0.5);
      }
      float noiseSignal(float2 q, float footprint) {
        float2 base=q;  // already on the lattice (latticePoint)
        octaveLattice(1.0);
        if (family>6.5&&family<7.5) return cellular(base);
        if (family>12.5) return texturedNoise(float3(base,0),false,footprint);
        if (family>8.5) return extendedNoise(float3(base,0),false)*(family>11.5?1-smoothstep(0.35,0.75,footprint/rippleSpacing):1);
        float sum=0.0,total=0.0,amplitude=1.0,frequency=1.0;
        for (int i=0;i<8;i++) {
          if (float(i)>=octaves) break;
          float detail=footprint*frequency*((family>2.5&&family<3.5)||(family>7.5&&family<8.5)?
              max(gaborFrequency,1.0):1.0);
          float coverage=1.0-smoothstep(0.35,0.75,detail);
          // Sub-pixel octaves are fully faded; skip their kernel evaluation.
          if (coverage>0.0) {
            octaveLattice(frequency);
            float value=family>7.5&&family<8.5?extendedNoise(float3(base*frequency,0),false):
              family<0.5||family>5.5?valueNoise(seed,base*frequency):
              family<1.5?perlin(seed,base*frequency):
              family<2.5?simplex(seed,base*frequency):
              family<3.5?gabor(seed,base*frequency):valueNoise(seed,base*frequency);
            if (family>3.5&&family<4.5) value=abs(value);
            else if (family>4.5&&family<5.5) value=1.0-abs(value);
            sum+=value*amplitude*coverage;
          }
          total+=amplitude;
          amplitude*=gain; frequency*=2.0;
        }
        float value=total>0.0?sum/total:0.0;
        if (family>3.5&&family<5.5) value=value*2.0-1.0;
        return clamp(value,-1.0,1.0);
      }
      float encodeChannel(float value) {
        return value<=0.0031308?12.92*value:
               1.055*pow(max(value,0.0),0.4166666666666667)-0.055;
      }
      // The mapped domain point q, turned, stretched and moved onto the noise lattice.
      float2 latticePoint(float2 p, float2 q) {
        float2 shift=noiseOffset;
        float4 m=noiseShape;
        bool controlled=noiseControlled.x+noiseControlled.y+noiseControlled.z+noiseControlled.w+
            noiseControlledRotation>0.5;
        if(controlled) {
          if(noiseControlled.x>0.5)shift.x=float(noiseOffsetX.eval(p).r);
          if(noiseControlled.y>0.5)shift.y=float(noiseOffsetY.eval(p).r);
          float2 stretch=noiseScaleXY;
          if(noiseControlled.z>0.5)stretch.x=float(noiseScaleX.eval(p).r);
          if(noiseControlled.w>0.5)stretch.y=float(noiseScaleY.eval(p).r);
          stretch=max(stretch,float2(1.0))*0.01;  // percent
          float turn=noiseRotation;
          if(noiseControlledRotation>0.5)turn=float(noiseRotationAt.eval(p).r);
          float r=radians(mod(turn,360.0));
          float c=cos(r),n=sin(r);
          m=float4(c/stretch.x,n/stretch.y,-n/stretch.x,c/stretch.y);
        }
        return float2(m.x*q.x+m.z*q.y,m.y*q.x+m.w*q.y)*scale-shift;
      }
      half4 main(float2 p) {
        float2 q=float2(dot(map0,p)+map2.x,dot(map1,p)+map2.y);
        float2 qdx=float2(dot(map0,pixelDx),dot(map1,pixelDx));
        float2 qdy=float2(dot(map0,pixelDy),dot(map1,pixelDy));
        float2 base=latticePoint(p,q);
        // Field-driven controls change across the pixel too: read the neighbours' points.
        bool controlled=noiseControlled.x+noiseControlled.y+noiseControlled.z+noiseControlled.w+
            noiseControlledRotation>0.5;
        float2 bdx,bdy;
        if(controlled) {
          bdx=latticePoint(p+pixelDx,q+qdx)-base;
          bdy=latticePoint(p+pixelDy,q+qdy)-base;
        } else {
          float4 m=noiseShape;
          bdx=float2(m.x*qdx.x+m.z*qdx.y,m.y*qdx.x+m.w*qdx.y)*scale;
          bdy=float2(m.x*qdy.x+m.z*qdy.y,m.y*qdy.x+m.w*qdy.y)*scale;
        }
        q=base;
        float2 dx=bdx*0.25, dy=bdy*0.25;
        float footprint=max(length(bdx),length(bdy));
        float signal;
        if (family>6.5&&family<7.5) {
          signal=noiseSignal(q-dx-dy,footprint)+noiseSignal(q+dx-dy,footprint)+
                 noiseSignal(q-dx+dy,footprint)+noiseSignal(q+dx+dy,footprint);
          signal*=0.25;
        } else {
          signal=noiseSignal(q,footprint);
        }
        float t=0.5+0.5*clamp(signal*contrast,-1.0,1.0);
        float4 linear=ramp(remapNoise(clamp(t,0.0,1.0)));
        if (linear.a<=0.0) return half4(0);
        return half4(linear);
      })";
  static const std::string expanded=[] {
    // The shared integer hash and Seamless cell wrapping come first: every family uses them.
    std::string value=std::string(cellular_noise_source())+std::string(source);
    const auto pos=value.find("float noiseSignal(float2 q, float footprint) {");
    std::string volume(noise_3d_source());
    volume.insert(volume.find("float noiseSignal3("),std::string(noise_phasor_source())+std::string(noise_extended_source())+std::string(noise_textured_source()));
    value.insert(pos,volume);
    const auto body=value.find("float noiseSignal(float2 q, float footprint) {");
    value.insert(body+std::string_view("float noiseSignal(float2 q, float footprint) {").size(),
      "if(useW>0.5)return noiseSignal3(q,footprint);");
    return value;
  }();
  static const std::string color_source =
      std::string("#version 300\n") + std::string(parameter_texture_source()) + std::string(gradient_ramp_source()) +
      std::string(noise_remap_source()) + expanded;
  // Fields/FX consume the scalar signal directly, not an authored color ramp.
  static const std::string scalar_source =
      std::string("#version 300\nfloat4 ramp(float t) { return float4(t,t,t,1.0); }\n") +
      std::string(parameter_texture_source()) + std::string(noise_remap_source()) + expanded;
  return scalar_only ? scalar_source : color_source;
}

// Structural switches (family, 2D/3D, Cellular metric/output) are compile-time
// constants per effect so the driver only compiles the selected branch; an
// all-branch shader took seconds to compile on first use.
// Seamless (tiled) noise is its own variant, so unwrapped noise pays nothing for it.
sk_sp<SkRuntimeEffect> specialized_noise_material_effect(
    const core::ScalarNoiseSettings& noise, bool scalar_only = true, bool tiled = false) {
  static std::mutex mutex;
  static std::map<std::array<int, 6>, sk_sp<SkRuntimeEffect>> effects;
  const auto family = static_cast<int>(noise.family);
  if (family < 0 || family > static_cast<int>(core::ScalarNoiseFamily::wave)) return nullptr;
  const bool cellular = noise.family == core::ScalarNoiseFamily::cellular;
  const std::array<int, 6> key{scalar_only ? 1 : 0, family, noise.use_w ? 1 : 0,
      cellular ? static_cast<int>(noise.cellular_metric) : 0,
      cellular ? static_cast<int>(noise.cellular_output) : 0, tiled ? 1 : 0};
  const std::scoped_lock lock(mutex);
  const auto [found, inserted] = effects.try_emplace(key);
  if (!inserted) return found->second;
  std::string source(noise_material_source(scalar_only));
  const auto constant = [&source](std::string_view name, int value) {
    const auto declaration = "uniform float " + std::string(name) + ";";
    const auto at = source.find(declaration);
    if (at == std::string::npos) return false;
    source.replace(at, declaration.size(), "const float " + std::string(name) + " = " +
        std::to_string(value) + ".0;");
    return true;
  };
  if (tiled) {
    constexpr std::string_view untiled = "const bool tiledNoise=false;";
    const auto at = source.find(untiled);
    if (at == std::string::npos) return nullptr;
    source.replace(at, untiled.size(), "const bool tiledNoise=true;");
  }
  if (!constant("family", key[1]) || !constant("useW", key[2]) ||
      (cellular && (!constant("cellularMetric", key[3]) ||
                    !constant("cellularOutput", key[4])))) return nullptr;
  const auto compiled=SkRuntimeEffect::MakeForShader(SkString(source),SkRuntimeEffectPriv::ES3Options());
  if(!compiled.effect)std::fprintf(stderr,"Shared noise family shader: %s\n",compiled.errorText.c_str());
  found->second = compiled.effect;
  return found->second;
}
