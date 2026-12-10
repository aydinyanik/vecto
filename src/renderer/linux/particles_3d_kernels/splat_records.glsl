// Gaussian Splat record decoding shared by tiles.comp (splat.glsl) and the shadow grid
// (splat_shadow.comp). Needs the buffers `channels` (static records), `table` (the frame's
// splat table, layout in splat.glsl), `live` (Field lanes) and `trails` (Exact normals).
const uint kSplatWords=9u,kSplatLobeWords=4u;
const float kSplatShape=8.;
uint splatCount(){return table[31];}
float splatTable(uint at){return uintBitsToFloat(table[at]);}
vec3 splatTable3(uint at){return vec3(splatTable(at),splatTable(at+1u),splatTable(at+2u));}
vec2 splatHalves(uint word){return unpackHalf2x16(word);}
vec2 splatSnorm(uint word){return max(vec2(ivec2(int(word<<16)>>16,int(word)>>16))/32767.,vec2(-1));}
vec3 splatCentre(uint j){uint b=j*kSplatWords;return uintBitsToFloat(uvec3(channels[b],channels[b+1u],channels[b+2u]));}
float splatOpacity(uint j){return float(channels[j*kSplatWords+6u]>>16u)/65535.;}
vec3 splatLogScale(uint j){uint b=j*kSplatWords;return vec3(splatHalves(channels[b+5u]),splatHalves(channels[b+6u]).x);}
vec4 splatRotation(uint j){uint b=j*kSplatWords;return vec4(splatSnorm(channels[b+3u]),splatSnorm(channels[b+4u]));}
mat3 splatRotationMatrix(uint j){
  vec4 q=splatRotation(j);
  float qw=q.x,qx=q.y,qy=q.z,qz=q.w;
  return mat3(1-2*(qy*qy+qz*qz),2*(qx*qy+qw*qz),2*(qx*qz-qw*qy),
              2*(qx*qy-qw*qz),1-2*(qx*qx+qz*qz),2*(qy*qz+qw*qx),
              2*(qx*qz+qw*qy),2*(qy*qz-qw*qx),1-2*(qx*qx+qy*qy));
}
// Field targets (section 8): the sampled value per splat, or the object's value without one.
float splatOpacityScale(uint j){
  return (table[45]&1u)!=0u?clamp(uintBitsToFloat(live[j])/100.,0.,1.):splatTable(16u);
}
float splatSizeScale(uint j){
  return (table[45]&2u)!=0u?clamp(uintBitsToFloat(live[splatCount()+j])/100.,0.,4.):splatTable(17u);
}
float splatOffsetMetres(uint j){
  return (table[45]&4u)!=0u?uintBitsToFloat(live[2u*splatCount()+j]):splatTable(47u);
}
// `n` turned to face the camera from object point `c`.
vec3 splatTowardCamera(vec3 n,vec3 c){
  bool away=table[35]!=0u?dot(n,splatTable3(36u))>0:dot(n,splatTable3(32u)-c)<0;
  return away?-n:n;
}
// The Fast normal (section 6): the splat's shortest axis, turned to face the camera.
vec3 splatNormal(uint j,vec3 c){
  vec3 s=splatLogScale(j);
  uint axis=s.x<=s.y && s.x<=s.z?0u:(s.y<=s.z?1u:2u);
  return splatTowardCamera(splatRotationMatrix(j)[axis],c);
}
// The Exact normal (section 6): decoded from the octahedral snorm16 pair stored at decode.
vec3 splatExactNormal(uint j){
  vec2 e=splatSnorm(trails[table[102]+j]);
  vec3 n=vec3(e,1-abs(e.x)-abs(e.y));
  if(n.z<0)n.xy=(1-abs(n.yx))*vec2(e.x>=0?1:-1,e.y>=0?1:-1);
  return normalize(n);
}
// The normal Normals selects (object space): Exact when the capture carries it, else Fast.
vec3 splatSurfaceNormal(uint j,vec3 c){
  return table[101]!=0u?splatExactNormal(j):splatNormal(j,c);
}
// The drawn centre: the capture's, moved along its normal by Offset in layer metres.
vec3 splatPlaced(uint j){
  vec3 c=splatCentre(j);
  float offset=splatOffsetMetres(j);
  if(offset==0 || isnan(offset) || isinf(offset))return c;
  vec3 n=splatSurfaceNormal(j,c);
  float reach=length(vec3(dot(splatTable3(80u),n),dot(splatTable3(84u),n),dot(splatTable3(88u),n)));
  return reach>0?c+n*(offset*splatTable(46u)/reach):c;
}
