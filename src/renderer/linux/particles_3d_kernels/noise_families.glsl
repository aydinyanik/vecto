// CPU-authoritative formulas from scalar_noise_evaluator.cpp, scalar_noise_3d.inc
// and scalar_noise_extended.inc. Signal settings are sampled by the shared editor.
float unitNoise(ivec3 p,uint seed,uint salt) {return (float(nh(p,seed^salt))+.5)/4294967296.;}
vec3 featureNoise(ivec3 p,uint seed,bool volume) {
  vec3 f=vec3(p)+vec3(unitNoise(p,seed,0x51ed270bu),unitNoise(p,seed,0x1b873593u),unitNoise(p,seed,0x68bc21ebu));
  if(!volume)f.z=0;return f;
}
vec3 gradientNoise(ivec3 p,uint seed,bool volume) {
  uint h=nh(p,seed);
  if(!volume) {float a=float(h&15u)*6.283185307179586/16.;return vec3(cos(a),sin(a),0);}
  const vec3 g[12]=vec3[12](vec3(1,1,0),vec3(-1,1,0),vec3(1,-1,0),vec3(-1,-1,0),
    vec3(1,0,1),vec3(-1,0,1),vec3(1,0,-1),vec3(-1,0,-1),vec3(0,1,1),vec3(0,-1,1),vec3(0,1,-1),vec3(0,-1,-1));
  return g[h%12];
}
float simplexCorner(ivec3 cell,ivec3 delta,vec3 f,float offset,uint seed,bool volume) {
  vec3 d=f-vec3(delta)+vec3(offset,offset,volume?offset:0);
  float t=(volume?.6:.5)-dot(d,d);
  return t>0?t*t*t*t*dot(gradientNoise(cell+delta,seed,volume),d):0;
}
float simplexNoise(vec3 p,uint seed,bool volume) {
  if(!volume) {
    ivec3 cell=ivec3(floor(p.xy+(p.x+p.y)*.36602540378443865),0);
    vec3 f=p-vec3(cell)+vec3(float(cell.x+cell.y)*.21132486540518713, float(cell.x+cell.y)*.21132486540518713,0);
    ivec3 a=f.x>f.y?ivec3(1,0,0):ivec3(0,1,0);
    float total=simplexCorner(cell,ivec3(0),f,0,seed,false)+simplexCorner(cell,a,f,.21132486540518713,seed,false)+
      simplexCorner(cell,ivec3(1,1,0),f,.42264973081037426,seed,false);
    return clamp(total/(.7071067811865475244*pow(4./9.,4.)),-1,1);
  }
  ivec3 cell=ivec3(floor(p+(p.x+p.y+p.z)/3.));
  vec3 f=p-vec3(cell)+float(cell.x+cell.y+cell.z)/6.;ivec3 a,b;
  if(f.x>=f.y) {
    if(f.y>=f.z){a=ivec3(1,0,0);b=ivec3(1,1,0);}
    else if(f.x>=f.z){a=ivec3(1,0,0);b=ivec3(1,0,1);}
    else {a=ivec3(0,0,1);b=ivec3(1,0,1);}
  } else {
    if(f.y<f.z){a=ivec3(0,0,1);b=ivec3(0,1,1);}
    else if(f.x<f.z){a=ivec3(0,1,0);b=ivec3(0,1,1);}
    else {a=ivec3(0,1,0);b=ivec3(1,1,0);}
  }
  return clamp(32*(simplexCorner(cell,ivec3(0),f,0,seed,true)+simplexCorner(cell,a,f,1./6.,seed,true)+
    simplexCorner(cell,b,f,1./3.,seed,true)+simplexCorner(cell,ivec3(1),f,.5,seed,true)),-1,1);
}
float metricNoise(vec3 d,vec4 n) {
  vec3 a=abs(d);if(n.y==0)return length(d);if(n.y==1)return a.x+a.y+a.z;
  if(n.y==2)return max(a.x,max(a.y,a.z));
  return pow(pow(a.x,n.z)+pow(a.y,n.z)+pow(a.z,n.z),1/n.z);
}
float signedNoiseDistance(float d,float bound) {return 2*clamp(d/bound,0,1)-1;}
void noiseSpan(vec3 p,float reach,ivec3 cell,int radius,bool volume,out ivec3 low,out ivec3 high) {
  low=max(ivec3(floor(p-reach)),cell-radius);high=min(ivec3(floor(p+reach)),cell+radius);
  if(!volume){low.z=0;high.z=0;}
}
float cellularNoise(vec3 p,uint seed,uint settings,bool volume) {
  vec4 n=nv(settings);ivec3 cell=ivec3(floor(p)),winner=ivec3(0);vec3 feature=vec3(0);
  float first=1e30,second=1e30;ivec3 low=cell-1,high=cell+1;
  if(!volume){low.z=0;high.z=0;}
  int radius=!volume && n.y==2?2:3;
  // Inner neighbors first, then exact bounded outer shell, preserving CPU tie order.
  for(int pass=0;pass<2;++pass) {
    for(int k=low.z;k<=high.z;++k)for(int j=low.y;j<=high.y;++j)for(int i=low.x;i<=high.x;++i) {
      ivec3 q=ivec3(i,j,k);if(pass==1 && all(lessThanEqual(abs(q-cell),ivec3(1))))continue;
      vec3 f=featureNoise(q,seed,volume);float d=metricNoise(f-p,n);
      if(d<first){second=first;first=d;winner=q;feature=f;}else if(d<second)second=d;
    }
    noiseSpan(p,second,cell,radius,volume,low,high);
  }
  float dim=volume?3:2;
  float bound=n.y==0?sqrt(dim):n.y==1?dim:n.y==2?1:pow(dim,1/n.z);
  float secondBound=volume?2*bound:n.y==0?sqrt(5.):n.y==1?3:n.y==2?2:pow(pow(2.,n.z)+1,1/n.z);
  if(n.x==0)return signedNoiseDistance(first,bound);
  if(n.x==1)return signedNoiseDistance(second,secondBound);
  if(n.x==2)return signedNoiseDistance(second-first,secondBound);
  if(n.x==4)return 2*unitNoise(winner,seed,0x7f4a7c15u)-1;
  if(n.x==3) {
    float s=n.w*bound,delta=max(s-(second-first),0);
    return signedNoiseDistance(max(0,first-(s>0?delta*delta/(4*s):0)),bound);
  }
  bool edge=n.x==5;ivec3 center=edge?cell:winner;vec3 a=feature-p;
  float result=1e30;low=center-1;high=center+1;if(!volume){low.z=0;high.z=0;}
  for(int pass=0;pass<2;++pass) {
    for(int k=low.z;k<=high.z;++k)for(int j=low.y;j<=high.y;++j)for(int i=low.x;i<=high.x;++i) {
      ivec3 q=ivec3(i,j,k);if(all(equal(q,winner)) || (pass==1 && all(lessThanEqual(abs(q-center),ivec3(1)))))continue;
      vec3 f=featureNoise(q,seed,volume);
      if(edge) {
        vec3 b=f-p;float separation=length(b-a);
        if(separation>1e-12)result=min(result,(dot(b,b)-dot(a,a))/(2*separation));
      } else result=min(result,metricNoise(f-feature,n));
    }
    if(edge && result<=0)break;
    noiseSpan(edge?p:feature,edge?length(a)+2*result:result,center,edge?6:radius,volume,low,high);
  }
  if(edge)return signedNoiseDistance(max(0,result),volume?bound*1.5:(sqrt(2.)+sqrt(5.))*.5);
  return signedNoiseDistance(result*.5,volume?bound:secondBound*.5);
}
float boxCellNoise(ivec3 cell,uint seed,float w,bool volume) {
  float a=2*unitNoise(cell,seed,0u)-1;if(!volume)return a;
  float b=2*unitNoise(cell+ivec3(0,0,1),seed,0u)-1;
  float value=mix(a,b,w),major=max(w,1-w),minor=min(w,1-w);
  if(abs(value)<=major-minor)return value/major;
  float tail=1-abs(value);return sign(value)*(1-tail*tail/(4*major*minor));
}
float extendedNoise(vec3 p,uint seed,uint settings,int family,bool volume) {
  ivec3 cell=ivec3(floor(p));
  if(family==9) {
    // Canonicalize signed zero exactly as the CPU's float-bit coordinate hash.
    ivec3 bits=ivec3(floatBitsToInt(p.x==0?0.:p.x),floatBitsToInt(p.y==0?0.:p.y),volume?floatBitsToInt(p.z==0?0.:p.z):0);
    return 2*unitNoise(bits,seed,0u)-1;
  }
  vec4 shape=nv(settings+4),ripple=nv(settings+8);
  if(family==10) {
    float w=volume?fract(p.z):0;
    if(shape.x==0)return boxCellNoise(cell,seed,w,volume);
    vec2 q=p.xy-.5,f=fract(q);ivec2 base=ivec2(floor(q));
    vec2 t=clamp((f-.5)/shape.x+.5,0,1),u=vec2(fade(t.x),fade(t.y));float value=0;
    for(int j=0;j<2;++j)for(int i=0;i<2;++i)
      value+=boxCellNoise(ivec3(base+ivec2(i,j),cell.z),seed,w,volume)*(i!=0?u.x:1-u.x)*(j!=0?u.y:1-u.y);
    return value;
  }
  bool spots=family==11;int radius=spots?1:2;float value=0,weightSum=0;
  for(int k=volume?cell.z-radius:0;k<=(volume?cell.z+radius:0);++k)
    for(int j=cell.y-radius;j<=cell.y+radius;++j)for(int i=cell.x-radius;i<=cell.x+radius;++i) {
      ivec3 q=ivec3(i,j,k);vec3 d=p-featureNoise(q,seed,volume);
      if(spots) {
        if(unitNoise(q,seed,0x967a889bu)>=shape.y)continue;
        float distance=length(d)/shape.z;
        float edge=shape.w>0?fade(clamp((1-distance)/shape.w,0,1)):(distance<1?1:0);
        value=max(value,edge);continue;
      }
      float distance=length(d);if(distance>=2)continue;
      float weight=exp(-ripple.y*distance)*fade(1-distance/2);
      float phase=6.283185307179586*(distance/ripple.x-(ripple.z-roundEven(ripple.z)));
      value+=weight*cos(phase);weightSum+=weight;
    }
  if(spots)return 2*value-1;
  return weightSum>1e-12?value/weightSum:0;
}
// Gabor and Phasor share bounded anisotropic support; 2D Gabor's legacy feature
// salts deliberately differ from featureNoise (the authoritative CPU contract).
// Phasor weighting: Copyright (c) 2025 Rune Skovbo Johansen, MPL-2.0,
// https://mozilla.org/MPL/2.0/ (Phacelle, https://www.shadertoy.com/view/t3KczR).
float kernelNoise(vec3 p,uint seed,uint settings,bool volume,bool phasor) {
  vec4 g=nv(settings+12);vec2 ph=nv(settings+16).xy;
  float angle=radians(g.w),c=cos(angle),s=sin(angle),reach=3*g.x;
  vec3 extent=reach*vec3(sqrt(c*c+s*s/(g.z*g.z)),sqrt(s*s+c*c/(g.z*g.z)),1);
  ivec3 cell=ivec3(floor(p));int radius=int(ceil(reach))+1;
  ivec3 low=max(ivec3(floor(p-extent)),cell-radius),high=min(ivec3(floor(p+extent)),cell+radius);
  if(!volume){low.z=0;high.z=0;}
  float real=0,imag=0,weights=0;
  for(int k=low.z;k<=high.z;++k)for(int j=low.y;j<=high.y;++j)for(int i=low.x;i<=high.x;++i) {
    ivec3 q=ivec3(i,j,k);vec3 feature=featureNoise(q,seed,volume);
    if(!volume&&!phasor)feature=vec3(vec2(q)+vec2(unitNoise(q,seed,0x68bc21ebu),unitNoise(q,seed,0x02e5be93u)),0);
    vec3 d=p-feature;float along=c*d.x+s*d.y,across=-s*d.x+c*d.y;
    float squared=(along*along+across*across*g.z*g.z+d.z*d.z)/(g.x*g.x);
    if(squared>=9)continue;
    float phase=6.283185307179586*(g.y*along+unitNoise(q,seed,0x967a889bu)+(phasor?ph.y-roundEven(ph.y):0));
    if(phasor){float w=max(0,exp(-.5*squared)-exp(-4.5));real+=w*cos(phase);imag+=w*sin(phase);weights+=w;}
    else {float r=sqrt(squared);real+=exp(-3.141592653589793*squared)*(r<=2.5?1:fade((3-r)/.5))*cos(phase);}
  }
  if(phasor){float denominator=max((1-ph.x)*weights,length(vec2(real,imag)));return denominator>1e-12?real/denominator:0;}
  float norm=volume?3*sqrt(g.x*g.x*g.x/(4*sqrt(2.)*g.z)):1.5*g.x/sqrt(g.z);
  return clamp(real/norm,-1,1);
}
// Textured families: CPU scalar_noise_textured.inc, adapted from @Peace and
// @lumiey noise collection, Copyright (c) 2026, MIT (https://opensource.org/licenses/MIT).
vec3 evolutionBasis(vec3 p) {float xy=p.x+p.y;return vec3(p.xy+xy*-.21132486540518711775+p.z*.57735026918962576451,-xy*.57735026918962576451+p.z*.57735026918962576451);}
vec2 evolutionOrigin(vec3 p) {return p.xy+(p.x+p.y)*-.21132486540518711775-p.z*.57735026918962576451;}
vec3 gradientSample(vec3 p,uint seed) {
  vec3 q=evolutionBasis(p),f=fract(q),u=vec3(fade(f.x),fade(f.y),fade(f.z)),du=30*f*f*(f-1)*(f-1);
  ivec3 cell=ivec3(floor(q));float value=0;vec3 d=vec3(0);
  for(int k=0;k<2;++k)for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
    ivec3 offset=ivec3(i,j,k);vec3 g=gradientNoise(cell+offset,seed,true);
    float n=dot(g,f-vec3(offset))/1.5;vec3 w=mix(1-u,u,vec3(offset)),s=mix(-du,du,vec3(offset));
    value+=n*w.x*w.y*w.z;
    d+=g/1.5*w.x*w.y*w.z+n*vec3(s.x*w.y*w.z,w.x*s.y*w.z,w.x*w.y*s.z);
  }
  return vec3(value,evolutionOrigin(d));
}
float scratchCell(vec2 local,ivec3 cell,uint salt,uint seed,float width,uint settings) {
  vec4 a=nv(settings+18);
  if(unitNoise(cell,seed,salt^0xa511e9b3u)>=a.z)return 0;
  float angle=6.283185307179586*unitNoise(cell,seed,salt^0x63d83595u),c=cos(angle),s=sin(angle);
  float shift=2*unitNoise(cell,seed,salt^0x8cb92ba7u)-1,phase=6.283185307179586*unitNoise(cell,seed,salt^0x3c6ef372u);
  precise float x=local.x*c-local.y*s+shift,y=local.y*c+local.x*s+shift;
  float t=clamp(abs(x-cos(phase+y*1.57)*a.y)/width,0,1);
  return (1-t*t*(3-2*t))*clamp(y*.5+.5,0,1);
}
float waveOctave(vec3 p,uint seed,uint settings) {
  vec3 q=evolutionBasis(p),f=fract(q),u=vec3(fade(f.x),fade(f.y),fade(f.z));ivec3 cell=ivec3(floor(q));
  vec4 a=nv(settings+22);float phase=nf(settings+26);phase-=roundEven(phase);
  float base=radians(a.z-360*roundEven(a.z/360)),sum=0,squares=0;
  for(int k=0;k<2;++k)for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
    ivec3 offset=ivec3(i,j,k),corner=cell+offset;vec2 origin=evolutionOrigin(vec3(corner));
    float angle=base+(2*unitNoise(corner,seed,0x5bd1e995u)-1)*3.141592653589793*a.w;
    float frequency=a.x*(1-a.y*unitNoise(corner,seed,0x27d4eb2fu));
    float along=dot(p.xy-origin,vec2(cos(angle),sin(angle)));vec3 w=mix(1-u,u,vec3(offset));float weight=w.x*w.y*w.z;
    sum+=weight*sin(6.283185307179586*(frequency*along+unitNoise(corner,seed,0x165667b1u)+phase));squares+=weight*weight;
  }
  return sum/sqrt(squares);
}
float texturedNoise(vec3 p,uint seed,uint settings,int family,int octaves,float roughness,bool volume) {
  // CPU cutoff is 1073741823/1024; its first excluded f32 value is 1048576.
  if(max(abs(p.x),max(abs(p.y),abs(p.z)))>=1048576.)return 0;
  float amplitude=1,scale=1,total=0,weight=0;vec2 slope=vec2(0);
  for(int octave=0;octave<octaves;++octave) {
    if(family==13) {
      precise vec2 q=p.xy*scale;float width=2*nf(settings+18);
      for(int layer=0;layer<8;++layer) {
        uint salt=0x2c1b3c6du*uint(layer+1)^0x297a2d39u*uint(octave+1);vec2 local=fract(q)*2-1;ivec2 cell=ivec2(floor(q));
        float t=volume?p.z*scale+.6180339887498949*layer+.3819660112501051*octave:0;
        float blend=sin(1.5707963267948966*fract(t));blend*=blend;
        float value=scratchCell(local,ivec3(cell,int(floor(t))),salt,seed,width,settings);
        if(volume)value=max(blend*value,(1-blend)*scratchCell(local,ivec3(cell,int(floor(t))-1),salt,seed,width,settings));
        total=max(total,amplitude*value);q=vec2(q.x+.7*q.y,-.7*q.x+q.y)-12.31;width*=sqrt(1.49);
      }
    } else if(family==14)slope+=amplitude*clamp(gradientSample(p*scale,seed).yz*.5+.5,0,1);
    else if(family==15)slope+=amplitude*gradientSample(p*scale,seed).yz;
    else total+=amplitude*waveOctave(p*scale,seed,settings);
    weight+=amplitude;amplitude*=family==14?.6+.4*roughness:roughness;scale*=2;
  }
  if(family==13)return 2*total-1;
  if(family==14)return sqrt(2.)*length(slope)/weight-1;
  if(family==15) {
    p.xy+=slope*nf(settings+21);total=0;amplitude=1;scale=1;
    for(int octave=0;octave<octaves;++octave){total+=amplitude*gradientSample(p*scale,seed).x;amplitude*=roughness;scale*=2;}
  }
  return clamp(total/weight,-1,1);
}
