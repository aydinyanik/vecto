// Matches scalar_noise_evaluator.cpp and scalar_noise_3d.inc; no alternate noise.
float nf(uint o) {return uintBitsToFloat(table[o]);}
vec4 nv(uint o) {return vec4(nf(o),nf(o+1),nf(o+2),nf(o+3));}
uint nh(ivec3 p,uint seed) {return mixbits(uint(p.x)*0x1f123bb5u^uint(p.y)*0x5f356495u^seed^uint(p.z)*0x9e3779b9u);}
float fade(float t) {return t*t*t*(t*(t*6-15)+10);}
float latticeNoise(vec3 p,uint seed,bool perlin,bool volume) {
  if(volume) {
    float xy=p.x+p.y,offset=xy*-.21132486540518711775,wz=p.z*.57735026918962576451;
    p=vec3(p.x+offset+wz,p.y+offset+wz,-xy*.57735026918962576451+wz);
  }
  ivec3 cell=ivec3(floor(p));vec3 f=fract(p),u=vec3(fade(f.x),fade(f.y),fade(f.z));
  const vec3 gradients[12]=vec3[12](vec3(1,1,0),vec3(-1,1,0),vec3(1,-1,0),vec3(-1,-1,0),
    vec3(1,0,1),vec3(-1,0,1),vec3(1,0,-1),vec3(-1,0,-1),vec3(0,1,1),vec3(0,-1,1),vec3(0,1,-1),vec3(0,-1,-1));
  float result=0;
  for(int k=0;k<(volume?2:1);++k)for(int j=0;j<2;++j)for(int i=0;i<2;++i) {
    uint hash=nh(cell+ivec3(i,j,k),seed);
    float value=(float(hash)+.5)/4294967296.0*2-1;
    if(perlin) {
      if(volume)value=dot(gradients[hash%12],f-vec3(i,j,k))/1.5;
      else {float angle=float(hash&15u)*6.283185307179586/16.;value=dot(vec2(cos(angle),sin(angle)),f.xy-vec2(i,j))/sqrt(2.);}
    }
    result+=value*(i!=0?u.x:1-u.x)*(j!=0?u.y:1-u.y)*(volume?(k!=0?u.z:1-u.z):1);
  }
  return clamp(result,-1,1);
}
#include "noise_families.glsl"
float rawSignalNoise(uint o,uint settings,vec3 p,uint seed) {
  vec4 n=nv(o),s=nv(o+4),e=nv(o+8);
  vec3 base=p*n.x-vec3(n.yz,0);base.z+=e.y!=0?e.x:0;
  float amplitude=1,scale=1,total=0,weight=0;
  if(s.x==7)return cellularNoise(base,seed,settings,true);
  if(s.x>=13)return texturedNoise(base,seed,settings,int(s.x),int(s.y),s.z,true);
  if(s.x>=9)return extendedNoise(base,seed,settings,int(s.x),true);
  for(int octave=0;octave<int(s.y);++octave) {
    float v=(s.x==3 || s.x==8)?kernelNoise(base*scale,seed,settings,true,s.x==8):s.x==2?simplexNoise(base*scale,seed,true):latticeNoise(base*scale,seed,s.x==1,true);
    if(s.x==4)v=abs(v);if(s.x==5)v=1-abs(v);
    total+=v*amplitude;weight+=amplitude;amplitude*=s.z;scale*=2;
  }
  float value=total/weight;if(s.x==4 || s.x==5)value=2*value-1;
  return value;
}
float signalNoise(uint o,uint settings,vec3 p,bool centerForce) {
  uint seed=table[o+7];float value=rawSignalNoise(o,settings,p,seed),family=nf(o+4);
  // Same exchangeable streams as the CPU Force Noise sampler; before contrast/remap.
  if(centerForce&&(family==4||family==5||family==7||family==11||family==13||family==15))
    value=(value-rawSignalNoise(o,settings,p,seed^0x6a09e667u))*.5;
  return clamp(value*nf(o+3),-1,1);
}
// Same bracketed cubic inversion as evaluate_spline_profile; no LUT smoothing.
float splineProfile(uint first,uint count,float position) {
  uint last=first+(count-1)*6;
  float x=clamp(position,0,1);
  if(x<=nf(first))return nf(first+1);
  if(x>=nf(last))return nf(last+1);
  uint end=first+6;
  while(end<last && nf(end)<x)end+=6;
  uint start=end-6;float span=nf(end)-nf(start);
  x=(x-nf(start))/span;float t=x;
  float outX=nf(start+4),inX=nf(end+2);
  if(outX!=span/3 || inX!=-span/3) {
    float c=3*outX/span,b=3*(1+inX/span)-2*c,a=1-b-c;
    float low=0,high=1;
    for(int iteration=0;iteration<40;++iteration) {
      float error=((a*t+b)*t+c)*t-x;if(error==0)break;
      if(error<0)low=t;else high=t;
      float derivative=(3*a*t+2*b)*t+c,next=(low+high)*.5;
      if(iteration<8 && derivative>0) {
        float candidate=t-error/derivative;
        if(candidate>low && candidate<high)next=candidate;
      }
      bool converged=abs(next-t)<=1e-12;t=next;if(converged)break;
    }
  }
  float u=1-t,a=nf(start+1),d=nf(end+1);
  return u*u*u*a+3*u*u*t*(a+nf(start+5))+3*u*t*t*(d+nf(end+3))+t*t*t*d;
}
float remapNoise(uint o,float value) {
  uint count=table[o+109];if(count==0)return value;
  return clamp(splineProfile(o+110,count,(value+1)*.5),-1,1);
}
float scalarNoise(uint o,vec3 p) {
  // Rotation and Scale X/Y turn and stretch the XY plane before Frequency (scalar_noise_shape).
  vec4 m=nv(o+40);
  vec3 q=vec3(m.x*p.x+m.z*p.y,m.y*p.x+m.w*p.y,p.z);
  return remapNoise(o,signalNoise(o+16,o+52,q,nf(o+26)==0));
}
