// Mirrors scalar_noise_3d.inc, including integer hashing and a true XYZ lattice.
// Follows cellular_noise_source(), which noise_material_source() places first.
std::string noise_3d_source() {
  return R"(
    uniform float useW;
    uniform float noiseW;
    float3 gradient3(int3 p) {
      int i=int(hash3(p,0u)%12u);
      return i==0?float3(1,1,0):i==1?float3(-1,1,0):i==2?float3(1,-1,0):i==3?float3(-1,-1,0):
        i==4?float3(1,0,1):i==5?float3(-1,0,1):i==6?float3(1,0,-1):i==7?float3(-1,0,-1):
        i==8?float3(0,1,1):i==9?float3(0,-1,1):i==10?float3(0,1,-1):float3(0,-1,-1);
    }
    // Seamless W: XY cells wrap with the tile and every XY corner walks through its
    // own W layers from a random phase, so Evolution never pauses everywhere at once
    // (the job of the diagonal basis below, which does not repeat in XY).
    // Returns the value and its XY derivative.
    float columnPhase(int2 c) {return unit3(int3(c,0),0x2545f491u);}
    float3 columnLattice3(float3 p,bool gradient) {
      int2 cell=int2(floor(p.xy));float2 f=p.xy-float2(cell);
      float2 u=float2(fadeValue(f.x),fadeValue(f.y)),du=30*f*f*(f-1)*(f-1);
      float value=0;float2 slope=float2(0);
      for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
        int2 c=cell+int2(i,j);float2 o=float2(i,j),d=f-o;
        float z=p.z+columnPhase(c),layer=floor(z),t=z-layer,ut=fadeValue(t);int k=int(layer);
        float3 g0=gradient3(int3(c,k)),g1=gradient3(int3(c,k+1));
        float n=gradient?mix(dot(g0,float3(d,t)),dot(g1,float3(d,t-1)),ut)/1.5:
          mix(2*unit3(int3(c,k),0u)-1,2*unit3(int3(c,k+1),0u)-1,ut);
        float2 dn=gradient?mix(g0.xy,g1.xy,ut)/1.5:float2(0);
        float2 w=mix(1-u,u,o),s=mix(-du,du,o);
        value+=n*w.x*w.y;slope+=dn*w.x*w.y+n*float2(s.x*w.y,w.x*s.y);
      }
      return float3(value,slope);
    }
    // Seamless Simplex with W: the row lattice, each vertex gradient turning
    // between its W layers from the vertex's own phase.
    float simplexRows3(float3 p) {
      float2 uv=float2(p.x+0.5*p.y,p.y);
      int2 base=int2(floor(uv));float2 f=uv-float2(base);
      int2 middle=f.x>f.y?int2(1,0):int2(0,1);
      float total=0;
      for(int corner=0;corner<3;corner++) {
        int2 vertex=base+(corner==0?int2(0):corner==1?middle:int2(1));
        float2 delta=p.xy-float2(float(vertex.x)-0.5*float(vertex.y),float(vertex.y));
        float radius=0.8-dot(delta,delta);
        if(radius>0) {
          int2 key=simplexRowCell(vertex);
          float z=p.z+columnPhase(key),layer=floor(z);int k=int(layer);
          float a0=6.283185307179586*unit3(int3(key,k),0x3c6ef372u);
          float a1=6.283185307179586*unit3(int3(key,k+1),0x3c6ef372u);
          float turn=a1-a0;turn-=6.283185307179586*floor(turn/6.283185307179586+0.5);
          float angle=a0+turn*fadeValue(z-layer);
          total+=radius*radius*radius*radius*dot(float2(cos(angle),sin(angle)),delta);
        }
      }
      return clamp(total*10.9,-1,1);
    }
    float lattice3(float3 p,bool gradient) {
      if(tiledNoise)return clamp(columnLattice3(p,gradient).x,-1,1);
      // Match the CPU's orthonormal Evolution basis; avoid synchronized lattice pauses.
      const float diagonal=0.57735026918962576451;
      float xy=p.x+p.y,offset=xy*-0.21132486540518711775,wz=p.z*diagonal;
      p=float3(p.x+offset+wz,p.y+offset+wz,-xy*diagonal+wz);
      int3 cell=int3(floor(p));float3 f=fract(p),u=float3(fadeValue(f.x),fadeValue(f.y),fadeValue(f.z));float result=0;
      for(int k=0;k<2;++k)for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
        int3 q=cell+int3(i,j,k);
        float3 g=gradient3(q);
        float v=gradient?dot(g,f-float3(i,j,k))/1.5:2.0*unit3(q,0u)-1.0;
        result+=v*(i==1?u.x:1-u.x)*(j==1?u.y:1-u.y)*(k==1?u.z:1-u.z);
      }
      return clamp(result,-1,1);
    }
    float simplexCorner3(int3 cell,int3 delta,float3 f,float offset) {
      float3 d=f-float3(delta)+offset;float t=0.6-dot(d,d);
      return t>0?t*t*t*t*dot(gradient3(cell+delta),d):0;
    }
    float simplex3(float3 p) {
      if(tiledNoise)return simplexRows3(p);
      int3 cell=int3(floor(p+(p.x+p.y+p.z)/3.0));
      float3 f=p-float3(cell)+(float(cell.x)+float(cell.y)+float(cell.z))/6.0;
      int3 a=int3(0),b=int3(0);
      if(f.x>=f.y) {
        if(f.y>=f.z){a=int3(1,0,0);b=int3(1,1,0);}
        else if(f.x>=f.z){a=int3(1,0,0);b=int3(1,0,1);}
        else{a=int3(0,0,1);b=int3(1,0,1);}
      } else {
        if(f.y<f.z){a=int3(0,0,1);b=int3(0,1,1);}
        else if(f.x<f.z){a=int3(0,1,0);b=int3(0,1,1);}
        else{a=int3(0,1,0);b=int3(1,1,0);}
      }
      return clamp(32.0*(simplexCorner3(cell,int3(0),f,0)+simplexCorner3(cell,a,f,1.0/6.0)+
        simplexCorner3(cell,b,f,1.0/3.0)+simplexCorner3(cell,int3(1),f,0.5)),-1,1);
    }
    // Gabor/Phasor support: along^2+(anisotropy*across)^2+w^2 < (3*bandwidth)^2.
    // Anisotropy >= 1 only narrows it, so the isotropic reach is a safe bound.
    float kernelReach() {return 3.0001*gaborBandwidth;}
    float3 kernelExtent(float c,float s) {
      float a=1/(gaborAnisotropy*gaborAnisotropy);
      return kernelReach()*float3(sqrt(c*c+s*s*a),sqrt(s*s+c*c*a),1);
    }
    float cellGap(int3 q,float3 p) {float3 g=max(max(float3(q)-p,p-float3(q)-1),0.0);return dot(g,g);}
    float distance3(float3 p) {return cellularDistance3(p,cellularMetric,minkowskiExponent);}
    float signedDistance3(float d,float bound){return 2.0*clamp(d/bound,0,1)-1.0;}
    float cellular3(float3 p) {
      CellularNearest3 nearest=cellularNearest3(p,1.0,cellularMetric,minkowskiExponent);
      int3 cell=int3(floor(p)),winner=nearest.winner;
      float first=nearest.first,second=nearest.second;float3 feature=nearest.feature;
      int3 lo,hi;
      float bound=cellularMetric<0.5?sqrt(3.0):cellularMetric<1.5?3.0:cellularMetric<2.5?1.0:pow(3.0,1.0/minkowskiExponent);
      if(cellularOutput<0.5)return signedDistance3(first,bound);
      if(cellularOutput<1.5)return signedDistance3(second,2*bound);
      if(cellularOutput<2.5)return signedDistance3(second-first,2*bound);
      if(cellularOutput<3.5){float s=cellularSmoothness*bound;float c=s>0?pow(max(s-(second-first),0),2)/(4*s):0;return signedDistance3(max(0,first-c),bound);}
      if(cellularOutput<4.5)return 2.0*unit3(winner,0x7f4a7c15u)-1.0;
      if(cellularOutput<5.5) {
        float edge=1e20;float3 a=feature-p;
        for(int k=-1;k<=1;++k)for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i) {
          int3 q=cell+int3(i,j,k);if(q==winner)continue;
          float3 b=feature3(q)-p;float separation=length(b-a);
          if(separation>1e-12)edge=min(edge,(dot(b,b)-dot(a,a))/(2*separation));
        }
        // A bisector is at least (|b|-|a|)/2 away: only features nearer than
        // |a|+2*edge can still shorten it.
        if(edge>0) {
          float reach=length(a)+2*edge;
          lo=int3(max(floor(p-reach),float3(cell)-6));hi=int3(min(floor(p+reach),float3(cell)+6));
          for(int k=lo.z;k<=hi.z;++k)for(int j=lo.y;j<=hi.y;++j)for(int i=lo.x;i<=hi.x;++i) {
            int3 q=int3(i,j,k),o=q-cell;
            if((o.x>=-1&&o.x<=1&&o.y>=-1&&o.y<=1&&o.z>=-1&&o.z<=1)||q==winner)continue;
            float3 b=feature3(q)-p;float separation=length(b-a);
            if(separation>1e-12)edge=min(edge,(dot(b,b)-dot(a,a))/(2*separation));
          }
        }
        return signedDistance3(max(0,edge),1.5*bound);
      }
      float radius=1e20;
      for(int k=-1;k<=1;++k)for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i) {
        if(i==0&&j==0&&k==0)continue;radius=min(radius,distance3(feature3(winner+int3(i,j,k))-feature));
      }
      lo=int3(max(floor(feature-radius),float3(winner)-3));hi=int3(min(floor(feature+radius),float3(winner)+3));
      for(int k=lo.z;k<=hi.z;++k)for(int j=lo.y;j<=hi.y;++j)for(int i=lo.x;i<=hi.x;++i) {
        int3 q=int3(i,j,k),o=q-winner;if(o.x>=-1&&o.x<=1&&o.y>=-1&&o.y<=1&&o.z>=-1&&o.z<=1)continue;
        radius=min(radius,distance3(feature3(q)-feature));
      }
      return signedDistance3(radius*0.5,bound);
    }
    float gabor3(float3 p) {
      int3 cell=int3(floor(p));int r=min(int(ceil(3*gaborBandwidth))+1,4);float sum=0;
      float radians=gaborAngle*0.017453292519943295;
      float c=cos(radians),s=sin(radians);
      // Visit only cells whose features can reach the kernel's support ellipsoid.
      float reach=kernelReach();float3 e=kernelExtent(c,s);
      int3 lo=int3(max(floor(p-e),float3(cell-int3(r)))),hi=int3(min(floor(p+e),float3(cell+int3(r))));
      for(int k=lo.z;k<=hi.z;++k)for(int j=lo.y;j<=hi.y;++j)for(int i=lo.x;i<=hi.x;++i) {
        int3 q=int3(i,j,k);if(cellGap(q,p)>=reach*reach)continue;
        float3 d=p-feature3(q);float along=c*d.x+s*d.y,across=-s*d.x+c*d.y;
        float n=length(float3(along,across*gaborAnisotropy,d.z))/gaborBandwidth;if(n>=3)continue;
        float taper=n<=2.5?1:fadeValue((3-n)/0.5);
        sum+=exp(-3.141592653589793*n*n)*taper*cos(6.283185307179586*(gaborFrequency*along+unit3(q,0x967a889bu)));
      }
      float variance=pow(gaborBandwidth,3.0)/(4*sqrt(2.0)*gaborAnisotropy);
      return clamp(sum/(3*sqrt(variance)),-1,1);
    }
    float noiseSignal3(float2 q,float footprint) {
      float3 base=float3(q,noiseW);  // q is already on the lattice (latticePoint)
      octaveLattice(1.0);
      if(family>6.5&&family<7.5)return cellular3(base);
      if(family>12.5)return texturedNoise(base,true,footprint);
      if(family>8.5)return extendedNoise(base,true)*(family>11.5?1-smoothstep(0.35,0.75,footprint/rippleSpacing):1);
      float amplitude=1,frequency=1,total=0,weight=0;
      for(int octave=0;octave<8;++octave) {
        if(float(octave)>=octaves)break;
        float detail=footprint*frequency*((family>2.5&&family<3.5)||(family>7.5&&family<8.5)?max(gaborFrequency,1.0):1.0);
        float coverage=1-smoothstep(0.35,0.75,detail);
        // Sub-pixel octaves are fully faded; skip their kernel evaluation.
        if(coverage>0) {
          octaveLattice(frequency);
          float3 p=base*frequency;
          float v=family>1.5&&family<2.5?simplex3(p):family>2.5&&family<3.5?gabor3(p):
            family>7.5&&family<8.5?extendedNoise(p,true):lattice3(p,family>0.5&&family<1.5);
          if(family>3.5&&family<4.5)v=abs(v);if(family>4.5&&family<5.5)v=1-abs(v);
          total+=v*amplitude*coverage;
        }
        weight+=amplitude;amplitude*=gain;frequency*=2;
      }
      float v=weight>0?total/weight:0;
      return family>3.5&&family<5.5?2*v-1:v;
    }
  )";
}
