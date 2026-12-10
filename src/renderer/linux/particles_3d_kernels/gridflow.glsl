// Grid Flow operators (particles-3d.md 7.4) follow each tick's Change Group records; metadata
// word 35 is the first record and word 36 ends them. Words: stride, first state channel,
// Change (Distance, Time), Plane (Any, XY, YZ, XZ), Turn (Both, Positive, Negative), Snap to
// Grid, Distance, Time, Variation, Heading Angle, its Variation and Chance, Pitch Angle, its
// Variation and Chance, Constrain, Cell Size, Seed, the grid-from-world pose at the step start
// (18-29) and its inverse (30-41), population count, population flags and the Condition word.
// Angles are radians.
// State channels, from the record's first: what is left of the segment (artboard units, or
// seconds when Change is Time), the distance travelled since the last turn (huge before the
// first), the direction's heading and pitch in the grid's frame, and bit 0 entered, bits 1-5
// the owning record's ordinal, bits 6-31 the segment number. The including kernel names its
// state buffer GRID_STATE. A kernel that defines AVOID_TRAILS includes avoid.glsl first: its
// particles then check every direction they take against the Trails (Avoid, 7.4).
bool gridOwned=false; // A Grid Flow operator steers this particle (set by gridStep).
const float kGridQuarter=1.57079632679,kGridHalf=3.14159265359;
uint gridHash(uint n) {n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;return n^(n>>16);}
// One draw per particle, Seed, segment and purpose: 1 length, 2-4 the Heading turn (chance,
// way, variation), 5-7 the Pitch turn.
float gridRandom(uint low,uint high,uint seed,uint segment,uint purpose) {
  uint key=gridHash(low)^gridHash(high^0x9e3779b9u)^gridHash(gridHash(seed)+segment*8u+purpose);
  return float(gridHash(key)>>8)*(1./16777216.);
}
float gridValue(uint o) {return uintBitsToFloat(table[o]);}
// The direction of a heading and pitch in the grid's frame. Heading turns in the plane, from
// its first axis towards its second; pitch tilts towards the plane's normal.
vec3 gridDirection(uint plane,float heading,float pitch) {
  vec3 first=plane==2u?vec3(0,1,0):vec3(1,0,0);
  vec3 second=plane==2u || plane==3u?vec3(0,0,1):vec3(0,1,0);
  vec3 normal=plane==2u?vec3(1,0,0):plane==3u?vec3(0,1,0):vec3(0,0,1);
  return (first*cos(heading)+second*sin(heading))*cos(pitch)+normal*sin(pitch);
}
// The direction a particle travels: on the lattice exactly the nearest axis.
vec3 gridCourse(uint plane,float heading,float pitch,bool snap) {
  vec3 unit=gridDirection(plane,heading,pitch);
  if(!snap)return unit;
  vec3 size=abs(unit);
  uint axis=size.x>=size.y && size.x>=size.z?0u:size.y>=size.z?1u:2u;
  vec3 exact=vec3(0);
  exact[axis]=unit[axis]<0?-1.:1.;
  return exact;
}
// Pulls an angle towards the nearest whole number of `size` steps by `amount`.
float gridConstrain(float angle,float size,float amount) {
  return size>1e-4 && amount>0?mix(angle,round(angle/size)*size,amount):angle;
}
// Heading in [-180, 180) degrees and pitch in [-90, 90]: a pitch over the pole continues down
// the far side. Then Constrain pulls both onto the object's angle steps.
void gridSettle(uint o,bool snap,inout float heading,inout float pitch) {
  pitch=mod(pitch+kGridHalf,2.*kGridHalf)-kGridHalf;
  if(pitch>kGridQuarter) {
    pitch=kGridHalf-pitch;
    heading+=kGridHalf;
  } else if(pitch<-kGridQuarter) {
    pitch=-kGridHalf-pitch;
    heading+=kGridHalf;
  }
  heading=mod(heading+kGridHalf,2.*kGridHalf)-kGridHalf;
  float amount=snap?1.:clamp(gridValue(o+15u),0.,1.);
  heading=gridConstrain(heading,snap?kGridQuarter:gridValue(o+9u),amount);
  if(table[o+3u]==0u)pitch=gridConstrain(pitch,snap?kGridQuarter:gridValue(o+12u),amount);
}
// The heading and pitch of a velocity in the grid's frame: its part in the plane, or every
// direction when Plane is Any.
void gridEnter(uint o,vec3 velocity,bool snap,out float heading,out float pitch) {
  uint plane=table[o+3u];
  vec3 local=conditionMap(o+18u,velocity,0.);
  float first=dot(local,gridDirection(plane,0.,0.)),second=dot(local,gridDirection(plane,kGridQuarter,0.));
  float normal=dot(local,gridDirection(plane,0.,kGridQuarter));
  heading=first==0 && second==0?0.:atan(second,first);
  pitch=plane==0u?atan(normal,length(vec2(first,second))):0.;
  gridSettle(o,snap,heading,pitch);
}
// The decision that ends segment `segment - 1`: a Heading turn and, when Plane is Any, a
// Pitch turn, each with its own chance.
void gridTurn(uint o,uint low,uint high,uint segment,bool snap,inout float heading,inout float pitch) {
  uint seed=table[o+17u],way=table[o+4u];
  if(gridRandom(low,high,seed,segment,2u)<gridValue(o+11u)) {
    float side=way==1u?1.:way==2u?-1.:gridRandom(low,high,seed,segment,3u)<.5?1.:-1.;
    float variation=snap?0.:gridValue(o+10u)*(2.*gridRandom(low,high,seed,segment,4u)-1.);
    heading+=side*((snap?kGridQuarter:gridValue(o+9u))+variation);
  }
  if(table[o+3u]==0u && gridRandom(low,high,seed,segment,5u)<gridValue(o+14u)) {
    float side=way==1u?1.:way==2u?-1.:gridRandom(low,high,seed,segment,6u)<.5?1.:-1.;
    float variation=snap?0.:gridValue(o+13u)*(2.*gridRandom(low,high,seed,segment,7u)-1.);
    pitch+=side*((snap?kGridQuarter:gridValue(o+12u))+variation);
  }
  gridSettle(o,snap,heading,pitch);
}
#ifdef AVOID_TRAILS
// The turns a Grid Flow particle may take to avoid a Trail: every allowed combination of a
// Heading and a Pitch step from `heading` and `pitch`, going straight on among them when
// `straight`. Returns their number and applies number `want`, if there is one.
uint gridAvoidTurn(uint o,uint want,bool straight,bool snap,uint low,uint high,uint draw,inout float heading,inout float pitch) {
  uint way=table[o+4u],seed=table[o+17u],count=0u;
  bool turns=snap || (gridValue(o+9u)>1e-4 && gridValue(o+11u)>0);
  bool tilts=table[o+3u]==0u && (snap || (gridValue(o+12u)>1e-4 && gridValue(o+14u)>0));
  float fromHeading=heading,fromPitch=pitch;
  for(int a=0;a<3;++a)for(int b=0;b<3;++b) {
    float turn=a==0?0.:a==1?1.:-1.,tilt=b==0?0.:b==1?1.:-1.;
    if(turn!=0 && (!turns || (way==1u && turn<0) || (way==2u && turn>0)))continue;
    if(tilt!=0 && (!tilts || (way==1u && tilt<0) || (way==2u && tilt>0)))continue;
    if(turn==0 && tilt==0 && !straight)continue;
    if(count++!=want)continue;
    float turnVariation=snap?0.:gridValue(o+10u)*(2.*gridRandom(low,high,seed,draw,8u)-1.);
    float tiltVariation=snap?0.:gridValue(o+13u)*(2.*gridRandom(low,high,seed,draw,9u)-1.);
    heading=fromHeading+turn*((snap?kGridQuarter:gridValue(o+9u))+turnVariation);
    pitch=fromPitch+tilt*((snap?kGridQuarter:gridValue(o+12u))+tiltVariation);
  }
  return count;
}
// Tries up to Max Tries of those turns for a particle at `point`, starting with a random one,
// and takes the first whose look-ahead is free.
bool gridAvoidSearch(uint tick,uint o,uint avoid,AvoidLook look,vec3 point,bool straight,bool snap,uint low,uint high,
    inout float heading,inout float pitch,inout vec3 forward) {
  uint plane=table[o+3u],draw=avoidBits>>1;
  float unusedHeading=heading,unusedPitch=pitch;
  uint options=gridAvoidTurn(o,0xffffffffu,straight,snap,low,high,0u,unusedHeading,unusedPitch);
  if(options==0u)return false;
  uint first=uint(avoidRandom(low,high,table[avoid+10u],draw,2u)*float(options));
  // Without angle variations a turn tried once stays blocked.
  bool varied=!snap && (gridValue(o+10u)>0 || gridValue(o+13u)>0);
  for(uint t=0u,tries=table[avoid+9u];t<tries && (varied || t<options);++t) {
    float tryHeading=heading,tryPitch=pitch;
    gridAvoidTurn(o,(first+t)%options,straight,snap,low,high,draw*64u+t,tryHeading,tryPitch);
    gridSettle(o,snap,tryHeading,tryPitch);
    vec3 along=conditionMap(o+30u,gridCourse(plane,tryHeading,tryPitch,snap),0.),unused;
    float size=length(along);
    if(!(size>0) || avoidHit(tick,look,point,along/size,false,unused))continue;
    heading=tryHeading;
    pitch=tryPitch;
    forward=along/size;
    return true;
  }
  return false;
}
#endif
// The segment a particle starts at `point` along `course`: artboard units, or seconds when
// `timed`. With Snap to Grid it ends on a lattice line: the first one ahead, then whole cells.
float gridSegment(uint o,vec3 course,vec3 point,uint low,uint high,uint segment,bool snap,bool timed) {
  float varied=1.+gridValue(o+8u)*(2.*gridRandom(low,high,table[o+17u],segment,1u)-1.);
  if(timed)return max(gridValue(o+7u)*varied,1e-4);
  float len=max(gridValue(o+6u)*varied,1e-3);
  if(!snap)return len;
  float cell=max(gridValue(o+16u),1e-3);
  uint axis=course.x!=0?0u:course.y!=0?1u:2u;
  float coordinate=(conditionMap(o+18u,point,1.)/cell)[axis];
  // A particle already on a line (within a thousandth of a cell) runs to the next one.
  float ahead=course[axis]>0?floor(coordinate+1e-3)+1.-coordinate:coordinate-(ceil(coordinate-1e-3)-1.);
  float cellLength=cell*length(conditionMap(o+30u,course,0.));
  return (ahead+max(round(len/cellLength),1.)-1.)*cellLength;
}
// After the Speed operators: turns the velocity along the particle's course, keeping its
// speed, and moves `position` so that the step's `position+=velocity*dt` ends where the path
// with its turns ends. At most eight turns a step; shorter segments wait for the next.
// `born` marks a particle's first step: its slot may still hold an earlier particle's state.
void gridStep(uint tick,uint i,inout vec3 position,inout vec3 velocity,float dt,inout uint flags,uint low,uint high,bool born) {
  uint first=table[tickMeta(tick)+35],end=table[tickMeta(tick)+36];
  if(first==end)return;
  uint stride=p.ticks.z,channel=table[first+1u];
  uint leftAt=channel*stride+i,travelledAt=(channel+1u)*stride+i,bitsAt=(channel+4u)*stride+i;
  // The first operator in hierarchy order whose scope and Conditions take this particle.
  uint population=(flags>>2)&0x1fffffu,record=0u,ordinal=0u;
  for(uint o=first;o<end && record==0u;o+=table[o]) {
    ++ordinal;
    uint count=table[o+42u];
    if(count!=0u && (population>=count || uintBitsToFloat(table[o+43u+population])==0))continue;
    if(gate(o))record=o;
  }
  uint bits=born?0u:GRID_STATE[bitsAt];
  if(record==0u) {
    if(bits!=0u || born)GRID_STATE[bitsAt]=0u; // Left Grid Flow: it enters anew later.
    return;
  }
  gridOwned=true;
  vec3 worldVelocity=worldVector(tick,velocity);
  float speed=length(worldVelocity);
  if(speed==0 || dt<=0) {
    if(born)GRID_STATE[bitsAt]=0u;
    return; // At rest: no direction to take.
  }
  bool snap=table[record+5u]!=0u,timed=!snap && table[record+2u]==1u;
  uint plane=table[record+3u],owner=min(ordinal,31u),segment=bits>>6;
  float left=uintBitsToFloat(GRID_STATE[leftAt]),travelled=uintBitsToFloat(GRID_STATE[travelledAt]);
  float heading=uintBitsToFloat(GRID_STATE[(channel+2u)*stride+i]),pitch=uintBitsToFloat(GRID_STATE[(channel+3u)*stride+i]);
  vec3 start=worldPoint(tick,position);
  // A new particle, another operator's particle or one a collider just turned continues
  // along its own velocity.
  bool entering=(bits&1u)==0u || ((bits>>1)&31u)!=owner || (flags&kCollided)!=0u;
  if(entering)gridEnter(record,worldVelocity,snap,heading,pitch);
  vec3 course=gridCourse(plane,heading,pitch,snap);
  vec3 along=conditionMap(record+30u,course,0.);
  float size=length(along);
  if(!(size>0))return; // A flattened frame has no such direction.
  vec3 forward=along/size,moved=vec3(0);
  if(entering) {
    segment=0u;
    travelled=1e30;
    left=gridSegment(record,course,start,low,high,segment,snap,timed);
  }
  // One unit of `left` covers `reach` artboard units; the step spends `budget` units of it.
  float reach=timed?speed:1.,budget=timed?dt:speed*dt;
  uint halted=0u; // Avoid: the particle stops (1) or dies (2) where the step has brought it.
#ifdef AVOID_TRAILS
  // Avoid (7.4): a Trail ahead on the current direction ends the segment here.
  uint avoid=avoidOperator(tick,flags);
  AvoidLook look;
  vec3 unused;
  if(avoid!=0u) {
    look=avoidLook(tick,avoid,i,low,high,speed,dt);
    if(avoidHit(tick,look,start,forward,false,unused)) {
      uint outcome=table[avoid+2u];
      if(outcome==0u) {
        if(gridAvoidSearch(tick,record,avoid,look,start,false,snap,low,high,heading,pitch,forward)) {
          segment=(segment+1u)&0x3ffffffu;
          // Just short of a whole step, so trails.comp records this turn as a corner.
          travelled=-1e-4;
          course=gridCourse(plane,heading,pitch,snap);
          left=gridSegment(record,course,start,low,high,segment,snap,timed);
        } else outcome=1u+table[avoid+3u];
      }
      avoidMark();
      if(outcome==1u || outcome==2u) {
        halted=outcome;
        budget=0;
      }
    }
  }
#endif
  for(uint turn=0u;turn<8u && halted==0u && budget>=left;++turn) {
    moved+=forward*left*reach;
    budget-=left;
    travelled=0;
    segment=(segment+1u)&0x3ffffffu;
#ifdef AVOID_TRAILS
    float fromHeading=heading,fromPitch=pitch;
#endif
    gridTurn(record,low,high,segment,snap,heading,pitch);
    course=gridCourse(plane,heading,pitch,snap);
    along=conditionMap(record+30u,course,0.);
    size=length(along);
    if(!(size>0))break;
    forward=along/size;
#ifdef AVOID_TRAILS
    // A turn onto a blocked direction: another turn, or straight on, from the turn point.
    if(avoid!=0u && avoidHit(tick,look,start+moved,forward,false,unused)) {
      uint outcome=table[avoid+2u];
      if(outcome==0u) {
        float freeHeading=fromHeading,freePitch=fromPitch;
        if(gridAvoidSearch(tick,record,avoid,look,start+moved,true,snap,low,high,freeHeading,freePitch,forward)) {
          heading=freeHeading;
          pitch=freePitch;
          course=gridCourse(plane,heading,pitch,snap);
        } else outcome=1u+table[avoid+3u];
      }
      avoidMark();
      if(outcome==1u || outcome==2u) {
        halted=outcome;
        budget=0;
        break;
      }
    }
#endif
    left=gridSegment(record,course,start+moved,low,high,segment,snap,timed);
  }
  moved+=forward*budget*reach;
  left=max(left-budget,0);
  travelled=min(travelled+budget*reach,1e30);
  vec3 turned=halted!=0u?vec3(0):forward*speed;
  if(halted==1u)flags|=kStuck;
  else if(halted==2u)flags=0u;
  position+=localVector(tick,moved-turned*dt);
  velocity=localVector(tick,turned);
  GRID_STATE[leftAt]=floatBitsToUint(left);
  GRID_STATE[travelledAt]=floatBitsToUint(travelled);
  GRID_STATE[(channel+2u)*stride+i]=floatBitsToUint(heading);
  GRID_STATE[(channel+3u)*stride+i]=floatBitsToUint(pitch);
  GRID_STATE[bitsAt]=1u|(owner<<1)|(segment<<6);
}
