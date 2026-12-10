// Follow Path operators (particles-3d.md 7.4) follow each tick's Spin/Align records; metadata
// word 32 is the first record and the next tick's offset ends them. Words: stride, end
// (Release, Loop, Kill), speed, strength, tube radius, range, path table offset, population
// count, start-from-world, world-from-start and world-from-end poses, population flags, Condition word.
// The path table (Particle3DPath) holds segments in the Follow object's frame below two
// levels of boxes. Applied after the forces and before the Speed operators.
#include "path_search.glsl"
// Shortest turn taking unit `from` to unit `to`, as a quaternion.
vec4 turnBetween(vec3 from,vec3 to) {
  float c=clamp(dot(from,to),-1,1);vec3 axis=cross(from,to);float s=length(axis);
  if(s<1e-6) {
    if(c>0)return vec4(0,0,0,1);
    axis=cross(from,abs(from.x)<.9?vec3(1,0,0):vec3(0,1,0));s=length(axis); // Opposite: any perpendicular.
  }
  return axisAngle(axis/s,atan(s,c));
}
vec3 simulationPoint(uint tick,vec3 point) {return localTick(tick)?frameMap(tick,16,point,1):point;}
vec3 pathTangent(uint e,float t) {
  vec3 along=mix(pathVector(e+6),pathVector(e+9),t);
  return dot(along,along)>0?along:pathVector(e+3)-pathVector(e);
}
// The displacement `distance` along the path from segment `s` at `t` (negative: backwards)
// and the tangent there, in the Follow object's frame, summed per segment so short steps
// keep full precision. Closed contours wrap; past an open end the path continues straight
// along the end tangent, so particles pass the end. Bounded to 64 segments.
void advancePath(uint base,uint s,float t,float distance,out vec3 shift,out vec3 tangent) {
  shift=vec3(0);
  for(uint k=0;k<64u;++k) {
    uint e=base+s*14u,flags=table[e+12];vec3 edge=pathVector(e+3)-pathVector(e);float size=length(edge);
    float room=distance>=0?(1-t)*size:t*size;
    if(abs(distance)<=room) {
      if(size>0){shift+=edge*(distance/size);t+=distance/size;}
      tangent=pathTangent(e,clamp(t,0,1));return;
    }
    shift+=edge*(distance>=0?1-t:-t);distance-=distance>=0?room:-room;
    if((flags&(distance>=0?2u:1u))!=0u) {
      tangent=pathTangent(e,distance>=0?1.0:0.0);shift+=normalize(tangent)*distance;return;
    }
    bool wrap=(flags&(distance>=0?4u:8u))!=0u;
    s=wrap?table[e+13]:(distance>=0?s+1u:s-1u);t=distance>=0?0.0:1.0;
  }
  tangent=pathTangent(base+s*14u,t);
}
// quatRotate(q, v) - v without cancellation.
vec3 rotationDelta(vec4 q,vec3 v) {vec3 t=2*cross(q.xyz,v);return q.w*t+cross(q.xyz,t);}
// One particle's step start in its simulation frame: steers `velocity` along the path of
// every Follow Path operator of its population. Loop moves `position` back to
// the path start; Kill frees the slot (flags 0).
void followStep(uint tick,inout vec3 position,inout vec3 velocity,float dt,inout uint flags) {
  uint first=table[tickMeta(tick)+32],end=table[tickMeta(tick)+33],population=(flags>>2)&0x1fffffu;
  if(first==end || dt<=0)return;
  for(uint o=first;o<end;o+=table[o]) {
    uint count=table[o+7];
    if(count!=0 && (population>=count || cf(o+table[o]-1-count+population)==0) || !gate(o))continue;
    float speed=cf(o+2),strength=cf(o+3),tube=cf(o+4),range=cf(o+5);
    vec3 world=worldPoint(tick,position),q=cmap(o+8,world,1);
    // Range bounds the local search through the pose's largest stretch (Frobenius bound).
    float limit=3.4e38;
    if(range>0) {
      float stretch=0;for(uint k=0;k<12;++k)if(k%4u!=3u)stretch+=cf(o+8+k)*cf(o+8+k);
      limit=range*range*stretch;
    }
    uint segment;float t;uint path=table[o+6];
    if(!closestOnPath(path,q,limit,segment,t))continue;
    uint base=path+8u+(table[path+3]+table[path+2])*8u,e=base+segment*14u,ends=table[e+12];
    vec3 local=mix(pathVector(e),pathVector(e+3),t);
    vec3 at=cmap(o+20,local,1),offset=world-at,direction=normalize(cmap(o+20,pathTangent(e,t),0));
    float gap=length(offset);
    if(range>0 && gap>range)continue;
    // Past an open end in the travel direction.
    bool forward=speed>=0;
    if((ends&(forward?2u:1u))!=0u && t==(forward?1.0:0.0) && dot(offset,forward?direction:-direction)>0) {
      uint mode=table[o+1];
      if(mode==0u)continue; // Release: flies on.
      if(mode==2u){flags=0u;return;}
      // Loop: the same offset and velocity, turned from this end's travel direction to the other end's.
      uint other=base+table[e+13]*14u;
      vec3 start=cmap(o+20,pathVector(other+(forward?0u:3u)),1),restart=normalize(cmap(o+20,pathVector(other+(forward?6u:9u)),0));
      vec4 turn=turnBetween(forward?direction:-direction,forward?restart:-restart);
      position=simulationPoint(tick,start+quatRotate(turn,offset));
      velocity=localVector(tick,quatRotate(turn,worldVector(tick,velocity)));
      continue;
    }
    if(strength<=0)continue;
    // Steering in path coordinates. The velocity relative to the moving path splits into a
    // path speed (along the path, with the offset turning as the path bends) and an offset
    // rate across it; the previous step's motion is first turned from the previous chord of the
    // path to this one.
    // Strength removes that share of their difference from Speed and from the return into
    // the tube each second; the return runs at a quarter of that rate (critically damped)
    // and 100% lands on the tube in one step. The step then advances along the path and
    // carries the offset through the turn, so particles keep their place in the stream
    // through bends without drifting. The path's own motion is added.
    float share=strength>=1?1:1-exp2(dt*log2(1-strength)),closing=strength>=1?1:1-exp2(.25*dt*log2(1-strength));
    vec3 motion=(cmap(o+32,local,1)-at)/tickValue(tick,2),relative=worldVector(tick,velocity)-motion,shift,tangent;
    float probe=dot(relative,direction)*dt;
    if(abs(probe)<1e-4)probe=speed<0?-1e-4:1e-4;
    vec3 back;advancePath(base,segment,t,-probe,back,tangent);
    advancePath(base,segment,t,probe,shift,tangent);
    vec4 turn=turnBetween(direction,normalize(cmap(o+20,tangent,0)));
    vec3 frame=(cmap(o+20,shift,0)+rotationDelta(turn,offset))/probe; // Frame velocity per unit path speed.
    // Previous chord to this one: no turn along a straight run, the corner turn across a vertex.
    vec3 before=-cmap(o+20,back,0),after=cmap(o+20,shift,0);
    if(dot(before,before)>0 && dot(after,after)>0)relative=quatRotate(turnBetween(normalize(before),normalize(after)),relative);
    float along=dot(relative,frame)/max(dot(frame,frame),1e-12);vec3 across=relative-along*frame;
    float kept=gap>tube?tube+(gap-tube)*(1-closing):gap;
    along=mix(along,speed,share);across=mix(across,gap>0?offset*((kept-gap)/(gap*dt)):vec3(0),share);
    advancePath(base,segment,t,along*dt,shift,tangent);
    turn=turnBetween(direction,normalize(cmap(o+20,tangent,0)));
    velocity=localVector(tick,cmap(o+20,shift,0)/dt+rotationDelta(turn,offset+across*dt)/dt+across+motion);
  }
}
