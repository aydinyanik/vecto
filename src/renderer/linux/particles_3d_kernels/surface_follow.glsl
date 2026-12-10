// Follow Surface operators (particles-3d.md 7.4): a particle within Capture Distance of the
// nearest object its operator lists flows over that object's surface. Metadata word 37 is the
// first record and word 38 ends them. Words: stride, flags (bit 0 Follow Surface Movement, bit
// 1 Separate), Capture Distance, Pull, Pull Variation, Offset, Offset Variation, Friction, Seed,
// Adhesion, Adhesion Variation, population count, population flags, the object count, kSurfaceFollowWords words per object (the first
// word of its distance grid in the grid pool, the length of one object unit in artboard units,
// and the start-from-world, end-from-world and world-from-end poses of four words a row), then
// the Condition word. Distances and the grid sampler come from avoid_surface.glsl, posable grids
// from surface_rig.glsl (both included first); the including kernel binds the grid pool as
// `surfaces` (binding 13). A posable grid holds the surface as it is shaped at the step start;
// how it deforms over the step comes from its posed triangles (surfaceRigCarry).
const uint kSurfaceFollowWords=38u;
float surfaceFollowWord(uint o) {return uintBitsToFloat(table[o]);}
uint surfaceFollowHash(uint n) {n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;return n^(n>>16);}
// One draw per particle, Seed and purpose (1 Pull, 2 Offset, 3 Adhesion), in [-1, 1).
float surfaceFollowRandom(uint low,uint high,uint seed,uint purpose) {
  uint key=surfaceFollowHash(low)^surfaceFollowHash(high^0x9e3779b9u)^surfaceFollowHash(surfaceFollowHash(seed^0x2545f491u)+purpose);
  return float(surfaceFollowHash(key)>>8)*(2./16777216.)-1.;
}
// The grid's slope at the object-frame point `q`, by central differences one cell wide.
vec3 surfaceFollowSlope(uint g,vec3 q) {
  float cell=avoidGridWord(g+3u);
  bool unused;
  return vec3(
      avoidSurfaceDistance(g,q+vec3(cell,0,0),unused)-avoidSurfaceDistance(g,q-vec3(cell,0,0),unused),
      avoidSurfaceDistance(g,q+vec3(0,cell,0),unused)-avoidSurfaceDistance(g,q-vec3(0,cell,0),unused),
      avoidSurfaceDistance(g,q+vec3(0,0,cell),unused)-avoidSurfaceDistance(g,q-vec3(0,0,cell),unused));
}
// The unit artboard direction away from the surface for an object-frame `slope`: the rows of
// the from-world pose at `pose` carry it out of the object's frame. Zero where the grid is flat.
vec3 surfaceFollowNormal(uint pose,vec3 slope) {
  vec3 away=avoidWords3(pose)*slope.x+avoidWords3(pose+4u)*slope.y+avoidWords3(pose+8u)*slope.z;
  float size=length(away);
  return size>0.?away/size:vec3(0);
}
// Runs after the Speed and Grid Flow operators and before Avoid and the move: each record whose
// scope and Conditions take the particle acts in hierarchy order. `startVelocity` is the
// velocity before this step's forces and operators: its speed is what a captured particle keeps,
// while only the part of their change along the surface stays, so gravity slides particles
// downhill without pressing them through. The pull to Offset is applied at the step end, in the
// surface's end pose, as a shift of the position.
void surfaceFollowStep(uint tick,inout vec3 position,inout vec3 velocity,vec3 startVelocity,float dt,uint flags,uint low,uint high) {
  uint first=table[tickMeta(tick)+37],end=table[tickMeta(tick)+38];
  if(first==end || dt<=0.)return;
  uint population=(flags>>2)&0x1fffffu;
  float tickLength=tickValue(tick,2);
  for(uint o=first;o<end;o+=table[o]) {
    uint count=table[o+11u];
    if(count!=0u && (population>=count || surfaceFollowWord(o+12u+population)==0.) || !gate(o))continue;
    uint base=o+12u+count,objects=table[base];
    float capture=surfaceFollowWord(o+2u);
    vec3 point=worldPoint(tick,position);
    // The nearest listed surface within Capture Distance (centre to surface).
    uint record=0u;
    float nearest=capture,signedDistance=0.;
    vec3 inGrid=vec3(0);
    for(uint k=0u;k<objects;++k) {
      uint r=base+1u+k*kSurfaceFollowWords,g=table[r];
      float scale=surfaceFollowWord(r+1u);
      vec3 q=avoidPose(r+2u,point,1.);
      vec3 lowCorner=avoidGridWords3(g+8u),highCorner=avoidGridWords3(g+11u);
      if(length(max(max(lowCorner-q,q-highCorner),vec3(0)))*scale>nearest)continue;
      bool within;
      float d=avoidSurfaceDistance(g,q,within)*scale;
      if(abs(d)<=nearest) {
        nearest=abs(d);
        signedDistance=d;
        record=r;
        inGrid=q;
      }
    }
    if(record==0u)continue;
    uint g=table[record];
    float scale=surfaceFollowWord(record+1u),cell=avoidGridWord(g+3u);
    bool closed=surfaces[g+7u]!=0u;
    vec3 slope=surfaceFollowSlope(g,inGrid),normal=surfaceFollowNormal(record+2u,slope);
    if(normal==vec3(0))continue; // No direction away from the surface here.
    // The surface's own motion at the particle over the step: the point carried from the start
    // pose to the end pose, and by a deforming model's own deformation there. A captured
    // particle is moved with it, so its velocity stays relative to the surface: the surface's
    // speeding up or slowing down never piles into the speed the turn keeps.
    bool movement=(table[o+1u]&1u)!=0u;
    vec3 carry=surfaceRigCarry(g,inGrid);
    vec3 motion=vec3(0);
    if(movement && tickLength>0.)motion=(avoidPose(record+26u,inGrid+carry,1.)-point)/tickLength;
    // Turn the step-start velocity, relative to the surface, into the tangent plane with its
    // speed kept; head-on it has no direction there and stops.
    vec3 before=worldVector(tick,startVelocity),after=worldVector(tick,velocity);
    vec3 along=before-normal*dot(before,normal);
    float speed=length(before),alongSpeed=length(along);
    vec3 turned=alongSpeed>1e-6*max(speed,1.)?along*(speed/alongSpeed):vec3(0);
    vec3 change=after-before;
    vec3 relative=turned+change-normal*dot(change,normal);
    // An open surface ends, or folds by more than about 60 degrees, where it no longer continues
    // a few cells from the particle's foot: ahead in its travel direction, or to one side while
    // it still continues behind (a particle that reaches an edge at a slant). There the operator
    // lets go and the particle flies on with its velocity, so it leaves an edge instead of
    // wrapping around it; one that lands near an edge heading inwards is still caught.
    if(!closed) {
      float slopeSize=length(slope);
      vec3 inward=slopeSize>0.?slope/slopeSize:vec3(0,0,1);
      float travel=length(relative);
      vec3 ahead=travel>0.?avoidPose(record+2u,relative/travel,0.):vec3(0);
      ahead-=inward*dot(ahead,inward);
      if(length(ahead)<1e-6)ahead=cross(inward,abs(inward.x)<.9?vec3(1,0,0):vec3(0,1,0));
      ahead=normalize(ahead);
      vec3 across=cross(inward,ahead);
      // The probes reach past the step's own travel, so a particle lets go before it steps into
      // the cell beside the edge, where the interpolated grid already leans around it.
      float reach=3.*cell+2.*travel*dt/scale;
      vec3 foot=inGrid-inward*(signedDistance/scale);
      bool unused;
      bool front=avoidSurfaceDistance(g,foot+ahead*reach,unused)>.5*reach;
      bool back=avoidSurfaceDistance(g,foot-ahead*reach,unused)>.5*reach;
      bool side=max(avoidSurfaceDistance(g,foot+across*reach,unused),avoidSurfaceDistance(g,foot-across*reach,unused))>.5*reach;
      if(front || (side && !back)) {
        velocity+=localVector(tick,motion); // It leaves with the surface's motion.
        continue;
      }
    }
    uint seed=table[o+8u];
    // Separate: the surface holds a particle with at most Adhesion. Where keeping it on needs
    // more, because it takes a convex bend too fast (speed squared over the bend's radius) or a
    // force pushes it off, the surface removes only Adhesion's share of its speed away from the
    // surface and the particle leaves with the rest: no turn, Friction or pull, and with Follow
    // Surface Movement it takes the surface's motion along, as at an open edge. Turns into the
    // surface are always followed.
    if((table[o+1u]&2u)!=0u) {
      float adhesion=max(surfaceFollowWord(o+9u)+surfaceFollowWord(o+10u)*surfaceFollowRandom(low,high,seed,3u),0.);
      float away=dot(after,normal),hold=adhesion*dt;
      if(away>hold+1e-5*max(length(after),1.)) {
        velocity=localVector(tick,after-normal*hold+motion);
        continue;
      }
    }
    // Pull and Offset per particle; an open surface has no inside and keeps the gap its grid
    // can still tell from zero.
    float pull=clamp(surfaceFollowWord(o+3u)+surfaceFollowWord(o+4u)*surfaceFollowRandom(low,high,seed,1u),0.,1.);
    float offset=surfaceFollowWord(o+5u)+surfaceFollowWord(o+6u)*surfaceFollowRandom(low,high,seed,2u);
    offset=max(offset,closed?0.:.6*cell*scale);
    // Friction: the share of the speed along the surface lost over each second.
    float friction=surfaceFollowWord(o+7u);
    relative*=friction>=1.?0.:exp2(dt*log2(1.-friction));
    // Where the particle ends the step, then the pull towards Offset there in the end pose:
    // that share of the gap closes over each second, independent of the step length. A
    // deforming surface is read in its start shape, which lies `carry` behind its end shape.
    vec3 landed=point+(motion+relative)*dt;
    vec3 inEnd=avoidPose(record+14u,landed,1.)-carry;
    bool within;
    float endDistance=avoidSurfaceDistance(g,inEnd,within)*scale;
    vec3 endNormal=surfaceFollowNormal(record+14u,surfaceFollowSlope(g,inEnd));
    float close=pull>=1.?1.:1.-exp2(dt*log2(1.-pull));
    velocity=localVector(tick,relative);
    position+=localVector(tick,motion*dt+endNormal*((offset-endDistance)*close));
    startVelocity=velocity;
  }
}
