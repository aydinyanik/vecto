// Form operators (particles-3d.md 7.4): particles travel to destinations on the Form's nested
// shapes and listed 3D objects and form them, taking their colour. Metadata word 38 is the first
// record and word 39 ends them. Words: stride, flags (bit 0 Braking, bit 1 Particle Speed, bits
// 2-3 On Arrival: Hold, Release, Kill; bit 4 Random; bits 5-7 Operation: Surface, Polygon
// Centers, Edges, Vertices Random, Vertices Ordered, Vertices Ordered Random; bit 8 Align to
// Normal), the first Form state channel, the Form index, Time, Time Variation, Min Speed, Brake
// Distance, Strength, Tolerance, Offset, Offset Variation, Color Amount, Seed, Align Distance,
// Align Strength, population count, target count, total weight, total entries; per target (30
// words from word 20) its table offset (a Particle3DShapeSource: kind 0 Fill, 1 Stroke or 5
// points in its frame, or kind 3 a mesh), its pose words offset (kind 3), its cumulative weight,
// first entry and entry count, a spare word, and the world-from-start (6) and world-from-end
// (18) poses of its frame; then population flags and the Condition word.
// State channels: the owning Form (bits 0-4, index plus one) and released mask (bits 8-31);
// the capture time (Time) or speed (Particle Speed); the colour reached as red | green halves;
// its blue half | the Color share as unorm16 << 16. Births clear them (particles.comp).
float formWord(uint o) {return uintBitsToFloat(table[o]);}
uint formHash(uint n) {n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;return n^(n>>16);}
uint formKey(uint low,uint high,uint seed,uint purpose) {
  return formHash(formHash(low)^formHash(high^0x9e3779b9u)^formHash(formHash(seed^0x63d83595u)+purpose));
}
// A unit in [0, 1) from the particle's identity, the Seed and `purpose`.
float formUnit(uint low,uint high,uint seed,uint purpose) {return float(formKey(low,high,seed,purpose)>>8)*(1./16777216.);}
// Set by formStep: the particle sits on its destination this step, so Avoid and Collide leave
// it alone.
bool formHeld;
// Hash-based nested uniform (Owen) scrambling of a 32-bit fixed-point coordinate (Burley 2020).
uint formScramble(uint x,uint seed) {
  x=bitfieldReverse(x);
  x+=seed;x^=x*0x6c50b47cu;x^=x*0xb82f1e52u;x^=x*0xc7afe638u;x^=x*0x8d22f6e6u;
  return bitfieldReverse(x);
}
// Sobol dimensions 0-2 of `index` (primitive polynomials 1, x + 1 and x^2 + x + 1).
uvec3 formSobol(uint index) {
  uvec3 x=uvec3(0);
  uint second=0x80000000u,third=0x80000000u,thirdBefore=0u;
  for(uint bit=0u;bit<32u && (index>>bit)!=0u;++bit) {
    if(((index>>bit)&1u)!=0u)x^=uvec3(1u<<(31u-bit),second,third);
    second^=second>>1u;
    // v(k) = v(k-1) ^ v(k-2) ^ (v(k-2) >> 2), with v(1) = 1 << 31 and v(2) = 3 << 30.
    uint next=bit==0u?0xc0000000u:third^thirdBefore^(thirdBefore>>2u);
    thirdBefore=third;third=next;
  }
  return x;
}
// Align to Normal, set by formStep for the orientation pass (formAlignStep): the destination's
// outward normal in the simulation frame and the share of the remaining turn this step.
vec3 formAlignNormal;
float formAlignShare;
// A Seed-shuffled order of [0, n): a Feistel permutation of the smallest even bit width
// covering n, cycle-walked into range.
uint formPermute(uint k,uint n,uint seed) {
  if(n<=1u)return 0u;
  uint half_=(findMSB(n-1u)+2u)/2u,mask=(1u<<half_)-1u;
  for(uint walk=0u;walk<64u;++walk) {
    uint left=k>>half_,right=k&mask;
    for(uint stage=0u;stage<4u;++stage) {
      uint next=left^(formHash(right^formHash(seed+stage*0x9e3779b9u))&mask);
      left=right;right=next;
    }
    k=(left<<half_)|right;
    if(k<n)return k;
  }
  return k%n;
}
float formDeterminant(uint m) {
  vec3 r0=vec3(formWord(m),formWord(m+1u),formWord(m+2u)),r1=vec3(formWord(m+4u),formWord(m+5u),formWord(m+6u));
  vec3 r2=vec3(formWord(m+8u),formWord(m+9u),formWord(m+10u));
  return dot(r0,cross(r1,r2));
}
// The unit normal in world space of the plane spanned by `e1` and `e2` in the frame the pose at
// `m` maps, turned to the side `side` points to (zero: as spanned).
vec3 formPlaneNormal(uint m,vec3 e1,vec3 e2) {
  vec3 n=cross(cmap(m,e1,0.),cmap(m,e2,0.))*(formDeterminant(m)<0.?-1.:1.);
  float size=length(n);
  return size>0.?n/size:vec3(0,0,-1);
}
vec3 formDirection(uint m,vec3 v) {
  // A surface normal transforms by the inverse transpose. The cofactor rows give
  // that direction without dividing by the determinant; retain its outward side.
  vec3 r0=vec3(formWord(m),formWord(m+1u),formWord(m+2u));
  vec3 r1=vec3(formWord(m+4u),formWord(m+5u),formWord(m+6u));
  vec3 r2=vec3(formWord(m+8u),formWord(m+9u),formWord(m+10u));
  vec3 n=vec3(dot(cross(r1,r2),v),dot(cross(r2,r0),v),dot(cross(r0,r1),v));
  if(dot(r0,cross(r1,r2))<0.)n=-n;
  float size=length(n);
  return size>0.?n/size:vec3(0,0,-1);
}
vec3 formHalves(uint at) {return vec3(unpackHalf2x16(table[at]),unpackHalf2x16(table[at+1u]).x);}
// The destination of the particle with identity (low, high) under the Form record `o`: its
// world position at the step start (`d0`) and end (`d1`), each moved by Offset along the
// target's outward normal there, the normal at the end (`normal`) and the target colour
// (`painted` false when the target carries none). Surface and Edges pick a target by its
// weight and a point on it as a Shape-mode birth does; Polygon Centers and Vertices Random pick
// an entry of all targets equally; the Ordered modes take entry (birth serial) mod the entry
// count, shuffled by Seed for Ordered Random. Even takes the picks from the first three Sobol
// dimensions over the birth serial, each Owen-scrambled from the Seed: any run of births covers
// every target in proportion without clumps or the lines a lattice sequence leaves. Random takes
// them from the identity and Seed. Mesh targets are posed by their pose words at both ends.
void formDestination(uint o,uint low,uint high,out vec3 d0,out vec3 d1,out vec3 normal,out vec3 color,out bool painted) {
  uint flags=table[o+1u],operation=(flags>>5u)&7u,seed=table[o+13u],targets=table[o+17u],entries=table[o+19u];
  vec3 u;
  if((flags&16u)!=0u) {
    u=vec3(formUnit(low,high,seed,1u),formUnit(low,high,seed,2u),formUnit(low,high,seed,3u));
  } else {
    uvec3 sobol=formSobol(low);
    uvec3 scrambled=uvec3(formScramble(sobol.x,formHash(seed^0x1b873593u)),formScramble(sobol.y,formHash(seed^0xcc9e2d51u)),
        formScramble(sobol.z,formHash(seed^0x85ebca6bu)));
    u=vec3(scrambled>>8u)*(1./16777216.);
  }
  // The target, and the entry index (counting Operations) or the pick within its weight.
  bool counting=operation==1u || operation>=3u;
  uint index=0u;
  if(operation>=4u) {
    index=entries==0u?0u:low%entries;
    if(operation==5u)index=formPermute(index,entries,formHash(seed^0x2545f491u));
  } else if(counting) {
    index=min(uint(u.x*float(entries)),max(entries,1u)-1u);
  }
  float total=formWord(o+18u),x=u.x*total,before=0.;
  uint t=o+20u;
  for(uint k=0u;k+1u<targets;++k,t+=30u) {
    if(counting?index<table[t+3u]+table[t+4u]:x<formWord(t+2u))break;
    before=formWord(t+2u);
  }
  float pick=clamp((x-before)/max(formWord(t+2u)-before,1e-30),0.,.99999994);
  uint source=table[t],pose=table[t+1u],kind=table[source+1u],count=table[source];
  uint local=counting?min(index-min(index,table[t+3u]),count-1u):0u;
  float offset=formWord(o+10u)+formWord(o+11u)*(2.*formUnit(low,high,seed,4u)-1.);
  painted=false;color=vec3(0);
  if(kind==3u) {
    // A mesh: an alias pick (Surface, Edges) or the entry itself, posed at both ends.
    uint entry=local;
    if(!counting) {
      float slot=pick*float(count);
      entry=min(uint(slot),count-1u);
      if(fract(slot)>=formWord(source+16u+7u*entry))entry=table[source+17u+7u*entry];
    }
    uint e=source+16u+7u*entry,part=table[e+2u],mode=table[source+2u];
    uint va=table[e+3u],vb=table[e+4u],vc=table[e+5u];
    vec3 na0,na1,nb0,nb1,nc0,nc1;
    vec3 a0=objectVertex(source,pose,part,va,0u,na0),a1=objectVertex(source,pose,part,va,1u,na1);
    vec3 n0,n1,w;
    if(mode==2u) {
      d0=cmap(t+6u,a0,1.);d1=cmap(t+18u,a1,1.);
      n0=formDirection(t+6u,na0);n1=formDirection(t+18u,na1);
      w=vec3(1,0,0);vb=va;vc=va;
    } else {
      vec3 b0=objectVertex(source,pose,part,vb,0u,nb0),b1=objectVertex(source,pose,part,vb,1u,nb1);
      if(mode==1u) {
        float s=u.y;
        d0=cmap(t+6u,mix(a0,b0,s),1.);d1=cmap(t+18u,mix(a1,b1,s),1.);
        n0=formDirection(t+6u,na0+nb0);n1=formDirection(t+18u,na1+nb1);
        w=vec3(1.-s,s,0);vc=vb;
      } else {
        vec3 c0=objectVertex(source,pose,part,vc,0u,nc0),c1=objectVertex(source,pose,part,vc,1u,nc1);
        float s=u.y,r=u.z;
        if(operation==1u){s=1./3.;r=1./3.;}
        else if(s+r>1.){s=1.-s;r=1.-r;}
        d0=cmap(t+6u,a0+s*(b0-a0)+r*(c0-a0),1.);d1=cmap(t+18u,a1+s*(b1-a1)+r*(c1-a1),1.);
        n0=formPlaneNormal(t+6u,b0-a0,c0-a0);n1=formPlaneNormal(t+18u,b1-a1,c1-a1);
        w=vec3(1.-s-r,s,r);
      }
    }
    vec3 tone=objectColor(source,part,uvec3(va,vb,vc),w);
    painted=tone.x>=0.;
    if(painted)color=tone;
    d0+=n0*offset;d1+=n1*offset;normal=n1;
    return;
  }
  // A flat table in its frame: an alias pick or the entry itself.
  uint entry=local;
  if(!counting) {
    float slot=pick*float(count);
    entry=min(uint(slot),count-1u);
    if(fract(slot)>=formWord(source+8u+12u*entry))entry=table[source+9u+12u*entry];
  }
  uint e=source+8u+12u*entry;
  vec3 a=vec3(formWord(e+2u),formWord(e+3u),formWord(e+4u));
  vec3 b=vec3(formWord(e+5u),formWord(e+6u),formWord(e+7u));
  vec3 c=vec3(formWord(e+8u),formWord(e+9u),formWord(e+10u));
  uint paint=table[source+6u]==0u?0u:source+table[source+6u]+6u*entry;
  painted=paint!=0u;
  // A parametric 3D primitive's mesh face, edge or vertex has an outward side: bit 16 of its
  // first blue word (particles_3d_frame.hpp).
  bool oriented=painted && (table[paint+1u]>>16u)!=0u;
  vec3 point,e1,e2;
  if(kind==5u) {
    point=a;e1=b;e2=c;
    if(painted)color=formHalves(paint);
  } else if(kind==0u) {
    float s=u.y,r=u.z;
    if(operation==1u){s=1./3.;r=1./3.;}
    else if(s+r>1.){s=1.-s;r=1.-r;}
    point=a+s*(b-a)+r*(c-a);e1=b-a;e2=c-a;
    if(painted)color=formHalves(paint)+s*(formHalves(paint+2u)-formHalves(paint))+r*(formHalves(paint+4u)-formHalves(paint));
  } else {
    // Stroke: c is the outline's outward normal in its plane; a mesh edge's c is its surface
    // normal, which the spanned plane then faces.
    point=mix(a,b,u.y);e1=b-a;e2=oriented?cross(c,e1):c;
    if(painted)color=mix(formHalves(paint),formHalves(paint+2u),u.y);
  }
  // A flat shape's plane normal faces the camera (-Z) for an unrotated frame.
  if(!oriented && cross(e1,e2).z>0.){vec3 swap=e1;e1=e2;e2=swap;}
  vec3 n0=formPlaneNormal(t+6u,e1,e2),n1=formPlaneNormal(t+18u,e1,e2);
  d0=cmap(t+6u,point,1.)+n0*offset;d1=cmap(t+18u,point,1.)+n1*offset;normal=n1;
}
// Whether Form record `o` acts on a particle of `population` in this step.
bool formApplies(uint o,uint population,uint owner) {
  uint count=table[o+16u];
  if((owner&(1u<<(8u+table[o+3u])))!=0u)return false; // Released by this Form.
  if(count!=0u && (population>=count || formWord(o+20u+30u*table[o+17u]+population)==0.))return false;
  return gate(o);
}
// Runs after Follow Surface and before Avoid and the move. A particle belongs to at most one
// Form: its owner while that one applies, else the first in hierarchy order that applies takes
// it. The steering velocity reaches the destination's step-end position at the latest (Time:
// the remaining gap closes over the remaining time; Particle Speed: at the capture speed,
// braked inside Brake Distance) plus the destination's own motion; Strength blends towards it.
// Arrival is a swept test of the step's motion relative to the destination.
void formStep(uint tick,uint i,inout vec3 position,inout vec3 velocity,float dt,float birth,inout uint flags,uint low,uint high) {
  formHeld=false;formAlignShare=0.;
  uint first=table[tickMeta(tick)+38],end=table[tickMeta(tick)+39];
  if(first==end || dt<=0. || flags==0u)return;
  uint channel=table[first+2u],at=channel*p.ticks.z+i;
  uint owner=state[at],population=(flags>>2)&0x1fffffu;
  // The owner while it applies, else the first Form that applies.
  uint chosen=0u,firstApplying=0u;
  for(uint o=first;o<end;o+=table[o]) {
    if(!formApplies(o,population,owner))continue;
    if(firstApplying==0u)firstApplying=o;
    if((owner&31u)==table[o+3u]+1u){chosen=o;break;}
  }
  if(chosen==0u)chosen=firstApplying;
  if(chosen==0u) {
    state[at]=owner&~31u;
    return;
  }
  uint o=chosen,recordFlags=table[o+1u],seed=table[o+13u];
  float stepStart=max(tickValue(tick,0),birth);
  vec3 x=worldPoint(tick,position),v=worldVector(tick,velocity);
  // A new capture records its time (Time) or speed (Particle Speed).
  if((owner&31u)!=table[o+3u]+1u) {
    owner=(owner&~31u)|(table[o+3u]+1u);
    float captured=(recordFlags&2u)!=0u?max(length(v),formWord(o+6u)):stepStart;
    state[at+p.ticks.z]=floatBitsToUint(captured);
  }
  float captured=uintBitsToFloat(state[at+p.ticks.z]);
  vec3 targetColor,d0,d1,normal;bool painted;
  formDestination(o,low,high,d0,d1,normal,targetColor,painted);
  vec3 gap=d0-x;
  float distance=length(gap),strength=formWord(o+8u),tolerance=max(formWord(o+9u),1e-3);
  uint arrival=(recordFlags>>2)&3u;
  bool arrived=false;
  vec3 steered=v;
  if(arrival==0u && strength>0. && distance<=tolerance) {
    // Held: sits on the destination with its motion.
    steered=(d1-x)/dt;
    arrived=true;
  } else if(strength>0.) {
    vec3 motion=(d1-d0)/dt,toward;
    if((recordFlags&2u)==0u) {
      float own=formWord(o+4u)*max(0.,1.+formWord(o+5u)*(2.*formUnit(low,high,seed,5u)-1.));
      float remaining=captured+own-stepStart;
      toward=remaining<=dt?gap/dt:gap/remaining;
    } else {
      float speed=captured;
      float brake=formWord(o+7u),minimum=formWord(o+6u);
      if((recordFlags&1u)!=0u && brake>0.)speed=max(minimum,speed*min(1.,distance/brake));
      toward=distance>0.?gap*(min(speed,distance/dt)/distance):vec3(0);
    }
    float share=strength>=1.?1.:1.-exp2(dt*log2(1.-strength));
    steered=mix(v,motion+toward,share);
    // Swept arrival: the step's motion relative to the destination passes within Tolerance.
    vec3 from=-gap,to=x+steered*dt-d1,along=to-from;
    float t=dot(along,along)>0.?clamp(-dot(from,along)/dot(along,along),0.,1.):0.;
    arrived=length(from+along*t)<=tolerance;
    if(arrived && arrival==0u)steered=(d1-x)/dt; // Hold lands exactly on it.
  }
  // Colour: the share of the remaining distance covered this step (all of it on arrival).
  float covered=arrived || distance<=0.?1.:clamp(1.-length(x+steered*dt-d1)/distance,0.,1.);
  if(painted && covered>0.) {
    uint blue=state[at+3u*p.ticks.z];
    float share=float(blue>>16)*(1./65535.);
    vec3 color=share>0.?vec3(unpackHalf2x16(state[at+2u*p.ticks.z]),unpackHalf2x16(blue&65535u).x):targetColor;
    color=clamp(mix(color,targetColor,covered),vec3(0),vec3(65504.));
    share=clamp(share+(formWord(o+12u)-share)*covered,0.,1.);
    state[at+2u*p.ticks.z]=packHalf2x16(color.rg);
    state[at+3u*p.ticks.z]=(packHalf2x16(vec2(color.b,0.))&65535u)|(uint(share*65535.+.5)<<16);
  }
  // Align to Normal: the share of the remaining turn that keeps step with the distance covered
  // inside Align Distance, so 100% Align Strength lies on the surface on arrival; a held
  // particle removes Align Strength of the rest each second.
  if((recordFlags&256u)!=0u && strength>0.) {
    float align=clamp(formWord(o+15u),0.,1.),reach=formWord(o+14u);
    float after=arrived?0.:length(x+steered*dt-d1);
    float f0=reach>0.?clamp(1.-distance/reach,0.,1.):(distance<=tolerance?1.:0.);
    float f1=reach>0.?clamp(1.-after/reach,0.,1.):(arrived?1.:0.);
    float share;
    if(arrival==0u && distance<=tolerance)share=align>=1.?1.:1.-exp2(dt*log2(1.-align));
    else share=1.-align*f0<=1e-6?1.:clamp(align*(f1-f0)/(1.-align*f0),0.,1.);
    vec3 turned=localVector(tick,normal);
    float size=length(turned);
    if(size>0. && share>0.){formAlignNormal=turned/size;formAlignShare=share;}
  }
  if(arrived && arrival==1u)owner=(owner&~31u)|(1u<<(8u+table[o+3u])); // Released: never taken again.
  state[at]=owner;
  if(arrived && arrival==2u){flags=0u;return;}
  formHeld=arrived && arrival==0u;
  velocity=localVector(tick,steered);
}
// Align to Normal (after the Spin and Align operators): turns the particle's Z axis onto the
// line of the destination normal with its face (-Z, towards the camera at identity) outwards,
// by the share formStep set.
void formAlignStep(inout vec4 q) {
  if(formAlignShare<=0.)return;
  vec3 current=quatRotate(q,vec3(0,0,1)),target=-formAlignNormal;
  float c=clamp(dot(current,target),-1.,1.);
  vec3 axis=cross(current,target);
  float s=length(axis),angle=atan(s,c);
  if(s<1e-6) {
    if(c>0.)return;
    axis=cross(current,abs(current.x)<.9?vec3(1,0,0):vec3(0,1,0));s=length(axis); // Opposite: any perpendicular.
  }
  q=quatMultiply(axisAngle(axis/s,formAlignShare*angle),q);
  q*=inversesqrt(max(dot(q,q),1e-30));
}
