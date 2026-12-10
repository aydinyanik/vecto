// Collide operators (particles-3d.md 7.4) follow each tick's forces; metadata word 28 is
// the first record and word 29 ends them. A record holds the collider's pose at the step start and end and
// their inverses: the particle's start maps through the start pose and its end through
// the end pose, so moving colliders push particles and fast ones cannot tunnel.
// Words: stride, shape, side, response, bounce, friction, radius, population count,
// half extent xyz, spare, start/end from world, world from start/end, population flags, Condition word.
// Flags: bit 0 frame, bit 1 alive, bits 2-22 population, bits 23-29 hits so far (stops at
// 127), bit 30 hit during the last step, bit 31 Stick stopped this particle.
const uint kStuck=0x80000000u;
const uint kCollided=0x40000000u;
uint collisionHits; // This particle's hits during this step (collisionStart, collide).
void collisionStart() {collisionHits=0u;}
// Flags with this step's hits recorded; a stuck particle has none after its last step's.
uint collisionFlags(uint flags) {
  if(flags==0u)return 0u;
  uint total=min(((flags>>23)&127u)+collisionHits,127u);
  return (flags&~(kCollided|(127u<<23)))|(total<<23)|(collisionHits!=0u?kCollided:0u);
}
float cf(uint o) {return uintBitsToFloat(table[o]);}
vec3 cmap(uint o,vec3 v,float w) {
  vec4 q=vec4(v,w);
  return vec3(dot(vec4(cf(o),cf(o+1),cf(o+2),cf(o+3)),q),dot(vec4(cf(o+4),cf(o+5),cf(o+6),cf(o+7)),q),
      dot(vec4(cf(o+8),cf(o+9),cf(o+10),cf(o+11)),q));
}
// A local normal through the transposed inverse at `o` (the world-from-local inverse transpose).
vec3 cnormal(uint o,vec3 n) {
  return vec3(cf(o)*n.x+cf(o+4)*n.y+cf(o+8)*n.z,cf(o+1)*n.x+cf(o+5)*n.y+cf(o+9)*n.z,cf(o+2)*n.x+cf(o+6)*n.y+cf(o+10)*n.z);
}
bool insideSolid(uint shape,vec3 q,vec3 h,float r) {
  if(shape==1u)return all(lessThanEqual(abs(q),h));
  if(shape==2u)return dot(q,q)<=r*r;
  vec3 d=q-vec3(0,clamp(q.y,-h.y,h.y),0);return dot(d,d)<=r*r;
}
// Entry of a→a+d into a sphere from outside: segment parameter in [0,1] or -1.
float enterSphere(vec3 a,vec3 d,vec3 c,float r,out vec3 n) {
  vec3 m=a-c;float A=dot(d,d),B=dot(m,d),C=dot(m,m)-r*r;n=vec3(0);
  if(C<=0 || A==0)return -1;
  float disc=B*B-A*C;if(disc<0)return -1;
  float t=(-B-sqrt(disc))/A;if(t<0 || t>1)return -1;
  n=normalize(m+t*d);return t;
}
// Entry into the solid from outside, with its outward local normal.
float enterSolid(uint shape,vec3 a,vec3 d,vec3 h,float r,out vec3 n) {
  n=vec3(0);
  if(shape==2u)return enterSphere(a,d,vec3(0),r,n);
  if(shape==1u) {
    float near=-1e30,far=1e30;int axis=-1;
    for(int i=0;i<3;++i) {
      if(d[i]==0) {if(abs(a[i])>h[i])return -1;continue;}
      float t1=(-h[i]-a[i])/d[i],t2=(h[i]-a[i])/d[i];
      if(min(t1,t2)>near){near=min(t1,t2);axis=i;}
      far=min(far,max(t1,t2));
    }
    if(axis<0 || near>far || near<0 || near>1)return -1;
    n[axis]=d[axis]>0?-1:1;return near;
  }
  // Capsule along local Y: the round ends, or the side between them.
  vec3 cap;float best=enterSphere(a,d,vec3(0,h.y,0),r,n),other=enterSphere(a,d,vec3(0,-h.y,0),r,cap);
  if(other>=0 && (best<0 || other<best)){best=other;n=cap;}
  vec2 m=a.xz,e=d.xz;float A=dot(e,e),B=dot(m,e),C=dot(m,m)-r*r,disc=B*B-A*C;
  if(C>0 && A>0 && disc>=0) {
    float t=(-B-sqrt(disc))/A,y=a.y+t*d.y;
    if(t>=0 && t<=1 && abs(y)<=h.y && (best<0 || t<best)){best=t;n=normalize(vec3(m.x+t*e.x,0,m.y+t*e.y));}
  }
  return best;
}
// First crossing of the local segment a→b, with the local normal facing the free side.
float hitCollider(uint shape,uint side,vec3 a,vec3 b,vec3 h,float r,out vec3 n) {
  n=vec3(0,-1,0);
  if(shape==0u)return a.y<0 && b.y>=0?-a.y/(b.y-a.y):-1; // Plane: solid below local -Y.
  if(side==0u)return enterSolid(shape,a,b-a,h,r,n);
  // Inside: leaving the solid is entering it backwards from the end point.
  if(!insideSolid(shape,a,h,r) || insideSolid(shape,b,h,r))return -1;
  float t=enterSolid(shape,b,a-b,h,r,n);n=-n;
  return t<0?-1:1-t;
}
// World start p0 and end p1 of this step, velocity v and the forces' velocity change dv.
// Up to four hits per step; returns whether anything changed.
bool collide(uint tick,vec3 p0,inout vec3 p1,inout vec3 v,vec3 dv,float dt,inout uint flags) {
  uint first=table[tickMeta(tick)+28],end=table[tickMeta(tick)+29],population=(flags>>2)&0x1fffffu;
  bool changed=false;vec3 a=p0;float left=dt; // Step time after the latest hit.
  for(uint pass=0;pass<4u;++pass) {
    float best=2;uint hit=0;vec3 normal=vec3(0);
    for(uint o=first;o<end;o+=table[o]) {
      uint count=table[o+7];
      if(count!=0 && (population>=count || cf(o+60+population)==0) || !gate(o))continue;
      vec3 n;float t=hitCollider(table[o+1],table[o+2],cmap(pass==0u?o+12:o+24,a,1),cmap(o+24,p1,1),
          vec3(cf(o+8),cf(o+9),cf(o+10)),cf(o+6),n);
      if(t>=0 && t<best){best=t;hit=o;normal=n;}
    }
    if(best>1)return changed;
    uint o=hit;changed=true;++collisionHits;
    vec3 local=mix(cmap(pass==0u?o+12:o+24,a,1),cmap(o+24,p1,1),best);
    vec3 at=cmap(o+48,local,1),surface=(at-cmap(o+36,local,1))/dt; // Collider velocity at the hit.
    normal=normalize(cnormal(o+24,normal));
    if(table[o+3]==2u){p1=at;flags=0;return true;} // Kill frees the slot, at the hit point.
    vec3 placed=at+normal*(1e-3+1e-6*max(abs(at.x),max(abs(at.y),abs(at.z))));
    if(table[o+3]==1u){p1=placed;v=vec3(0);flags|=kStuck;return true;}
    vec3 relative=v-surface;float approach=dot(relative,normal);
    if(approach<0) {
      // Contacts slower than twice this step's push into the surface rest rather than bounce.
      float bounce=-approach>2*abs(dot(dv,normal))?cf(o+4):0,change=-(1+bounce)*approach;
      vec3 tangent=relative-approach*normal;float slide=length(tangent);
      if(slide>0)tangent*=max(0,slide-cf(o+5)*change)/slide;
      relative=tangent-bounce*approach*normal;
    }
    left*=1-best;v=surface+relative;a=placed;p1=placed+v*left;
  }
  return changed;
}
vec3 localPoint(uint tick,vec3 point) {return localTick(tick)?frameMap(tick,16,point,1):point;}
// One particle's step in its simulation frame: `before` is its position at the step start.
void collideStep(uint tick,vec3 before,inout vec3 position,inout vec3 velocity,vec3 dv,float dt,inout uint flags) {
  if(table[tickMeta(tick)+28]==table[tickMeta(tick)+29] || dt<=0)return;
  vec3 end=worldPoint(tick,position),v=worldVector(tick,velocity);
  if(collide(tick,worldPoint(tick,before),end,v,dv,dt,flags)){position=localPoint(tick,end);velocity=localVector(tick,v);}
}
