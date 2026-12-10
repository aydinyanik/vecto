// Avoid operators (particles-3d.md 7.4): a particle looks ahead along its direction for Trail
// segments (avoid_layout.glsl, avoidgrid.comp) and for the objects its operator lists
// (avoid_surface.glsl, included first) and reacts before it would cross a Trail or enter an
// object's margin. The including kernel binds the Trail histories as `trails` and the lookup
// as `grid`, names its state buffer AVOID_STATE and defines AVOID_TRAILS before
// gridflow.glsl, whose particles take one of their Grid Flow turns instead of the turn below.
// State channel (push ids.w from bit 8, or zero): bit 0 a detection during the last step, the
// bits above count the particle's detections.
uint avoidBits; // This particle's state word; the kernel reads and writes it.
float avoidValue(uint o) {return uintBitsToFloat(table[o]);}
uint avoidHash(uint n) {n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;return n^(n>>16);}
// One draw per particle, Seed, detection and purpose: 1 the particle's Detection Distance,
// 2 the first Grid Flow turn tried, 3 the side tried first.
float avoidRandom(uint low,uint high,uint seed,uint draw,uint purpose) {
  uint key=avoidHash(low)^avoidHash(high^0x9e3779b9u)^avoidHash(avoidHash(seed^0x51ed270bu)+draw*8u+purpose);
  return float(avoidHash(key)>>8)*(1./16777216.);
}
void avoidMark() {avoidBits=(((avoidBits>>1)+1u)<<1)|1u;}
// Whether the Avoid record `o` looks for Trails: Avoid Trails is on (flags bit 1) and the
// tick has a Trail lookup (push ids.x).
bool avoidTrails(uint o) {return p.ids.x!=0u && (table[o+4u]&2u)!=0u;}
// The first Avoid operator in hierarchy order whose scope and Conditions take this particle,
// or zero. An operator with nothing to look for (no Trails and no objects) takes none.
uint avoidOperator(uint tick,uint flags) {
  uint population=(flags>>2)&0x1fffffu;
  for(uint o=table[tickMeta(tick)+36];o<table[tickMeta(tick)+37];o+=table[o]) {
    if(!avoidTrails(o) && avoidSurfaces(o)==0u)continue;
    uint count=table[o+11u];
    if(count!=0u && (population>=count || uintBitsToFloat(table[o+12u+population])==0))continue;
    if(gate(o))return o;
  }
  return 0u;
}
// What one particle's look-aheads share during a step.
struct AvoidLook {
  uint self;       // Its slot.
  uint record;     // Its Avoid record.
  float thickness; // Trail half-thickness, artboard units.
  float reach;     // How far ahead it looks, from the particle.
  float travel;    // How far it moves in this step.
  bool trails;     // It looks for Trails.
  bool own;        // Its own Trail counts.
  float cell;      // Lookup cell size of the tick.
};
AvoidLook avoidLook(uint tick,uint o,uint self,uint low,uint high,float speed,float dt) {
  AvoidLook look;
  look.self=self;
  look.record=o;
  look.thickness=avoidValue(o+7u);
  look.trails=avoidTrails(o);
  look.travel=speed*dt;
  float varied=1.+avoidValue(o+6u)*(2.*avoidRandom(low,high,table[o+10u],0u,1u)-1.);
  // Never shorter than the step's travel, so a fast particle cannot jump a Trail or into an
  // object.
  look.reach=max(avoidValue(o+5u)*varied,look.travel);
  look.cell=0.;
  if(look.trails) {
    // Never longer than the lookup's cells cover (a speed gained during this very step).
    look.cell=avoidCellSize(tick);
    float covered=2.*(look.cell/1.001-look.thickness)-uintBitsToFloat(grid[0]);
    look.reach=min(look.reach,max(covered,0.));
  }
  look.own=(table[o+4u]&1u)!=0u;
  return look;
}
// Squared distance between the segments a-b and c-d, and where along a-b it is reached.
float avoidSegments(vec3 a,vec3 b,vec3 c,vec3 d,out float s) {
  vec3 first=b-a,second=d-c,offset=a-c;
  float firstSize=dot(first,first),secondSize=dot(second,second),along=dot(second,offset),t=0;
  s=0;
  if(firstSize>1e-12 && secondSize<=1e-12)s=clamp(-dot(first,offset)/firstSize,0.,1.);
  else if(firstSize<=1e-12 && secondSize>1e-12)t=clamp(along/secondSize,0.,1.);
  else if(firstSize>1e-12) {
    float lead=dot(first,offset),both=dot(first,second),span=firstSize*secondSize-both*both;
    // Parallel segments (within a fifth of a degree, far above single-precision noise): every
    // point of the first is as near as another, and the particle's end of it is taken.
    if(span>1e-5*firstSize*secondSize)s=clamp((both*along-lead*secondSize)/span,0.,1.);
    t=(both*s+along)/secondSize;
    if(t<0) {
      t=0;
      s=clamp(-lead/firstSize,0.,1.);
    } else if(t>1) {
      t=1;
      s=clamp((both-lead)/firstSize,0.,1.);
    }
  }
  vec3 gap=a+first*s-(c+second*t);
  return dot(gap,gap);
}
// Whether the look-ahead of a particle at `point` along the unit `direction` closes in on a
// Trail segment to within Thickness. A segment that is nearest at the particle itself does not
// count: the particle is leaving it or running alongside, as Trails from one birth point and
// the particle's own newest piece do. With `nearest`, `along` is the direction of the segment
// met first and `best` how far along the look-ahead it is met, results that do not depend on
// the order of the lists; otherwise the first find ends the search.
bool avoidTrailHit(uint tick,AvoidLook look,vec3 point,vec3 direction,bool nearest,out vec3 along,out float best) {
  along=vec3(0);
  vec3 from=point,to=point+direction*look.reach;
  ivec3 home=avoidCell(.5*(from+to),look.cell);
  uint slots=p.slots.z,visited[27],seen=0u,bestNode=0u;
  float now=tickValue(tick,0),limit=look.thickness*look.thickness;
  bool hit=false;
  best=2;
  for(int dz=-1;dz<=1;++dz)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx) {
    uint bucket=avoidBucket(home+ivec3(dx,dy,dz));
    // Hash collisions can map two cells to one bucket; visit each bucket once.
    bool repeat=false;
    for(uint v=0u;v<seen;++v)repeat=repeat || visited[v]==bucket;
    if(repeat)continue;
    visited[seen++]=bucket;
    for(uint node=grid[avoidHeads()+bucket];node!=0u;node=grid[node]) {
      // The node's Trail, ring position and slot.
      uint index=node-avoidNodes(),o=p.ids.x+1u,row=0u,ring=1u;
      for(uint t=0u;t<table[p.ids.x];++t) {
        row=table[o];
        ring=table[o+1u];
        if(index<ring*slots)break;
        index-=ring*slots;
        o+=4u+table[o+3u]+3u*table[o+2u];
      }
      uint position=index/slots,slot=index%slots;
      if(slot==look.self && !look.own)continue;
      uint samples=(row+3u)*slots,count=trails[row*slots+slot];
      vec4 newer;
      if(position==count%ring) {
        uint snapshot=avoidSnapshots()+4u*slot;
        newer=vec4(uintBitsToFloat(grid[snapshot]),uintBitsToFloat(grid[snapshot+1u]),uintBitsToFloat(grid[snapshot+2u]),now);
      } else newer=avoidSample(tick,samples,position,slot);
      vec3 older=avoidSample(tick,samples,(position+ring-1u)%ring,slot).xyz;
      float s;
      if(avoidSegments(from,to,newer.xyz,older,s)>limit || !(s*look.reach>1e-3))continue;
      if(!nearest)return true;
      if(!hit || s<best || (s==best && node<bestNode)) {
        hit=true;
        best=s;
        bestNode=node;
        along=older-newer.xyz;
      }
    }
  }
  return hit;
}
// Whether the look-ahead of a particle at `point` along the unit `direction` meets a Trail or
// an object's margin. With `nearest`, `along` is the direction to turn towards first, for
// whichever is met first: the Trail segment's direction, or the direction along the object's
// surface (zero when the particle heads straight at it).
bool avoidHit(uint tick,AvoidLook look,vec3 point,vec3 direction,bool nearest,out vec3 along) {
  along=vec3(0);
  float best=2;
  bool hit=look.trails && avoidTrailHit(tick,look,point,direction,nearest,along,best);
  if(hit && !nearest)return true;
  if(avoidSurfaces(look.record)==0u)return hit;
  float share;
  vec3 normal;
  if(!avoidSurfaceHit(look.record,look.reach,look.travel,point,direction,nearest,share,normal))return hit;
  if(!hit || share<best)along=direction-normal*dot(direction,normal);
  return true;
}
// Stops (1) or kills (2) a particle.
void avoidHalt(uint outcome,inout vec3 velocity,inout uint flags) {
  if(outcome==1u) {
    flags|=kStuck;
    velocity=vec3(0);
  } else flags=0u;
}
// After the Speed and Grid Flow operators, for a particle no Grid Flow operator steers: on a
// detection it stops, dies or turns, keeping its speed, in Turn Angle steps to either side of
// its direction in the plane of that direction and the Trail or surface met, towards running
// alongside it first.
void avoidStep(uint tick,uint i,vec3 position,inout vec3 velocity,float dt,inout uint flags,uint low,uint high) {
  uint o=avoidOperator(tick,flags);
  if(o==0u)return;
  vec3 worldVelocity=worldVector(tick,velocity);
  float speed=length(worldVelocity);
  if(speed==0 || dt<=0)return;
  vec3 forward=worldVelocity/speed,point=worldPoint(tick,position),along,unused;
  AvoidLook look=avoidLook(tick,o,i,low,high,speed,dt);
  if(!avoidHit(tick,look,point,forward,true,along))return;
  uint outcome=table[o+2u],draw=avoidBits>>1;
  avoidMark();
  if(outcome==0u) {
    vec3 axis=cross(forward,along);
    float size=length(axis),side=dot(forward,along)>=0?1.:-1.;
    if(size>1e-4*length(along))axis/=size;
    else {
      // Straight at the Trail's own line or at the surface: turn in the artboard plane.
      axis=abs(forward.z)<.99?vec3(0,0,1):vec3(1,0,0);
      axis=normalize(axis-forward*dot(axis,forward));
      side=avoidRandom(low,high,table[o+10u],draw,3u)<.5?1.:-1.;
    }
    vec3 across=cross(axis,forward);
    for(uint t=0u,tries=table[o+9u];t<tries;++t) {
      float angle=float(t/2u+1u)*avoidValue(o+8u);
      if(angle>3.14159265)break;
      angle*=(t&1u)==0u?side:-side;
      vec3 turned=forward*cos(angle)+across*sin(angle);
      if(avoidHit(tick,look,point,turned,false,unused))continue;
      velocity=localVector(tick,turned*speed);
      return;
    }
    outcome=1u+table[o+3u]; // No direction is free.
    if(outcome==3u)return;
  }
  avoidHalt(outcome,velocity,flags);
}
