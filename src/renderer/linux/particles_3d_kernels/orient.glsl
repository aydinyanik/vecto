// Orientation of oriented systems (particles-3d.md 7.1, quaternion.glsl): births, frame
// changes and the Spin and Align operators. The includer declares `table` and `p`.
#include "quaternion.glsl"
uint orientHash(uint n) {n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;return n^(n>>16);}
float orientRandom(uint n) {return float(orientHash(n)>>8)*(1.0/16777216.0);}
vec3 orientDirection(uint seed) {
  float z=orientRandom(seed)*2-1,angle=orientRandom(seed+1u)*6.28318530718;
  return vec3(sqrt(max(0,1-z*z))*vec2(cos(angle),sin(angle)),z);
}
// Starting orientation: the turn from identity towards a uniformly random orientation
// (Shoemake), scaled by `variation`, so 1 is uniform and 0 faces the front.
vec4 birthOrientation(uint seed,float variation) {
  if(variation<=0)return vec4(0,0,0,1);
  float u=orientRandom(seed),a=orientRandom(seed+1u)*6.28318530718,b=orientRandom(seed+2u)*6.28318530718;
  vec4 q=vec4(sqrt(1-u)*sin(a),sqrt(1-u)*cos(a),sqrt(u)*sin(b),sqrt(u)*cos(b));
  if(q.w<0)q=-q;
  float halfAngle=acos(clamp(q.w,0,1)),s=length(q.xyz);
  return s>0?axisAngle(q.xyz/s,2*halfAngle*min(variation,1)):vec4(0,0,0,1);
}
// The rotation part of a frame change (`matrix` is a 3x4 frame word, space.glsl), so a
// particle entering the other frame keeps its look. Scale and shear are removed.
vec4 frameTurn(uint tick,uint matrix) {
  vec3 x=frameMap(tick,matrix,vec3(1,0,0),0),y=frameMap(tick,matrix,vec3(0,1,0),0);
  x=normalize(x);y=normalize(y-x*dot(x,y));vec3 z=cross(x,y);
  float trace=x.x+y.y+z.z;vec4 q;
  if(trace>0){float s=.5/sqrt(trace+1);q=vec4((y.z-z.y)*s,(z.x-x.z)*s,(x.y-y.x)*s,.25/s);}
  else if(x.x>y.y && x.x>z.z){float s=2*sqrt(1+x.x-y.y-z.z);q=vec4(.25*s,(y.x+x.y)/s,(z.x+x.z)/s,(y.z-z.y)/s);}
  else if(y.y>z.z){float s=2*sqrt(1+y.y-x.x-z.z);q=vec4((y.x+x.y)/s,.25*s,(z.y+y.z)/s,(z.x-x.z)/s);}
  else {float s=2*sqrt(1+z.z-x.x-y.y);q=vec4((z.x+x.z)/s,(z.y+y.z)/s,.25*s,(x.y-y.x)/s);}
  return q;
}
// Spin and Align operators (particles-3d.md 7.4) follow each tick's Kill records; metadata
// word 31 is the first record and word 32 (the first Follow Path record) ends them. Words: stride, role
// (0 Spin, 1 Align), axis, rate (radians per second), rate variation, strength, Spin axis
// xyz in artboard space, seed, population count, population flags, Condition word. `low`/`high` are
// the particle identity; `velocity` is the step's final velocity in the simulation frame.
void turnStep(uint tick,inout vec4 q,vec3 velocity,float dt,uint flags,uint low,uint high) {
  uint first=table[tickMeta(tick)+31],end=table[tickMeta(tick)+32],population=(flags>>2)&0x1fffffu;
  if(first==end || dt<=0)return;
  for(uint o=first;o<end;o+=table[o]) {
    uint count=table[o+10];
    if(count!=0 && (population>=count || uintBitsToFloat(table[o+11+population])==0) || !gate(o))continue;
    uint axis=table[o+2];
    if(table[o+1]==0u) {
      uint seed=orientHash(low^table[o+9])^orientHash(high+0x9e3779b9u*table[o+9]);
      float rate=uintBitsToFloat(table[o+3])*(1+uintBitsToFloat(table[o+4])*(2*orientRandom(seed)-1));
      // Random: an axis fixed to the particle. X/Y/Z: the Spin object's axis.
      if(axis==0u)q=quatMultiply(q,axisAngle(orientDirection(seed+1u),rate*dt));
      else {
        vec3 world=vec3(uintBitsToFloat(table[o+6]),uintBitsToFloat(table[o+7]),uintBitsToFloat(table[o+8]));
        vec3 turn=localVector(tick,world);float size=length(turn);
        if(size>0)q=quatMultiply(axisAngle(turn/size,rate*dt),q);
      }
    } else {
      float speed=length(velocity),strength=uintBitsToFloat(table[o+5]);
      if(speed==0 || strength<=0)continue; // At rest: no direction to follow.
      vec3 current=quatRotate(q,vec3(axis==0u?1:0,axis==1u?1:0,axis==2u?1:0)),target=velocity/speed;
      float c=clamp(dot(current,target),-1,1);vec3 normal=cross(current,target);float s=length(normal),angle=atan(s,c);
      if(s<1e-6) {
        if(c>0)continue;
        normal=cross(current,abs(current.x)<.9?vec3(1,0,0):vec3(0,1,0));s=length(normal); // Opposite: any perpendicular.
      }
      // Strength removes that share of the remaining turn each second, independent of the step.
      float share=strength>=1?1:1-exp2(dt*log2(1-strength));
      q=quatMultiply(axisAngle(normal/s,share*angle),q);
    }
    q*=inversesqrt(max(dot(q,q),1e-30));
  }
}
