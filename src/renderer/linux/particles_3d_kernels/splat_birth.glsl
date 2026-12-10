// Emit From Splats (gaussian-splats.md 8): a Gaussian Splat source's birth table (kind 4,
// kParticleSplatHeaderWords in particles_3d_frame.hpp) and the capture's static records
// (splat.glsl layout, nine words per splat), bound as `texels` (binding 12). Birth `ordinal`
// of a run of `requested` takes splat floor(ordinal * count / requested). The includer declares
// `table`, `texels` and quaternion.glsl.
float splatBirthWord(uint at) {return uintBitsToFloat(table[at]);}
vec2 splatBirthSnorm(uint word) {return max(vec2(ivec2(int(word<<16)>>16,int(word)>>16))/32767.,vec2(-1));}
// The turn of a 3x3 frame's columns with scale and shear removed (orient.glsl frameTurn).
vec4 splatBirthTurn(vec3 x,vec3 y) {
  x=normalize(x);y=normalize(y-x*dot(x,y));vec3 z=cross(x,y);
  float trace=x.x+y.y+z.z;vec4 q;
  if(trace>0){float s=.5/sqrt(trace+1);q=vec4((y.z-z.y)*s,(z.x-x.z)*s,(x.y-y.x)*s,.25/s);}
  else if(x.x>y.y && x.x>z.z){float s=2*sqrt(1+x.x-y.y-z.z);q=vec4(.25*s,(y.x+x.y)/s,(z.x+x.z)/s,(y.z-z.y)/s);}
  else if(y.y>z.z){float s=2*sqrt(1+y.y-x.x-z.z);q=vec4((y.x+x.y)/s,.25*s,(z.y+y.z)/s,(z.x-x.z)/s);}
  else {float s=2*sqrt(1+z.z-x.x-y.y);q=vec4((z.x+x.z)/s,(z.y+y.z)/s,.25*s,(x.y-y.x)/s);}
  return q;
}
// The splat's centre (`origin`, object space), its thinnest axis (`normal`), linear colour
// (`tint`), turn and packed log scales and opacity in the simulation frame given by the rows
// `rx`, `ry`, `rz` (state channels 19-20). A splat the source's Crop, Min Opacity, Splat Size or
// Max Splat Size hides is born with zero opacity, as the capture draws it.
void splatBirth(uint source,uint ordinal,uint requested,vec4 rx,vec4 ry,vec4 rz,out vec3 origin,out vec3 normal,
                out vec3 tint,out vec4 turn,out uint scales,out uint opacityWord) {
  uint total=table[source+2u];
  uint j=requested>=total?ordinal:min(uint(floor(float(ordinal)*float(total)/float(requested))),total-1u);
  uint b=j*9u;
  origin=uintBitsToFloat(uvec3(texels[b],texels[b+1u],texels[b+2u]));
  vec2 wx=splatBirthSnorm(texels[b+3u]),yz=splatBirthSnorm(texels[b+4u]);
  vec4 q=vec4(wx.y,yz.x,yz.y,wx.x);
  q*=inversesqrt(max(dot(q,q),1e-30));
  vec3 logScale=vec3(unpackHalf2x16(texels[b+5u]),unpackHalf2x16(texels[b+6u]).x);
  float opacity=float(texels[b+6u]>>16u)/65535.*splatBirthWord(source+11u);
  vec3 sh0=vec3(unpackHalf2x16(texels[b+7u]),unpackHalf2x16(texels[b+8u]).x);
  tint=max(.28209479177387814*sh0+.5,vec3(0));
  if(table[source+14u]!=0u)tint=mix(tint/12.92,pow((tint+.055)/1.055,vec3(2.4)),greaterThan(tint,vec3(.04045)));
  uint axis=logScale.x<=logScale.y && logScale.x<=logScale.z?0u:(logScale.y<=logScale.z?1u:2u);
  vec3 unit=vec3(0);unit[axis]=1;
  normal=quatRotate(q,unit);
  float size=splatBirthWord(source+12u);
  uint crop=table[source+3u];
  bool visible=size>0 && opacity>=max(splatBirthWord(source+10u),1./255.);
  if(crop!=0u) {
    vec3 low=vec3(splatBirthWord(source+4u),splatBirthWord(source+5u),splatBirthWord(source+6u));
    vec3 high=vec3(splatBirthWord(source+7u),splatBirthWord(source+8u),splatBirthWord(source+9u));
    bool inside=all(greaterThanEqual(origin,low)) && all(lessThanEqual(origin,high));
    visible=visible && inside==(crop==1u);
  }
  float limit=splatBirthWord(source+13u);
  if(limit>0 && exp(max(max(logScale.x,logScale.y),logScale.z))*size>limit)visible=false;
  // Into the simulation frame: the rows' rotation turns the splat, their uniform scale sizes it.
  vec3 cx=vec3(rx.x,ry.x,rz.x),cy=vec3(rx.y,ry.y,rz.y),cz=vec3(rx.z,ry.z,rz.z);
  float det=dot(cx,cross(cy,cz)),placed=pow(max(abs(det),1e-30),1./3.);
  // A mirroring placement is the turn of x and y with z reflected: the covariance it maps to is
  // the splat's with its rotation conjugated by that reflection, which flips the axis's x and y.
  if(det<0)q.xy=-q.xy;
  turn=quatMultiply(splatBirthTurn(cx,cy),q);
  logScale+=log(max(size,1e-30)*placed);
  scales=packHalf2x16(logScale.xy);
  opacityWord=(packHalf2x16(vec2(logScale.z,0))&0xffffu)|(uint(clamp(visible?opacity:0.,0.,1.)*65535.+.5)<<16u);
}
