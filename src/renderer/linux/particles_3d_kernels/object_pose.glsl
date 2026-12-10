// Kind-3 tables (4.2): a glTF model or Solid mesh at rest (Particle3DShapeSource kind 3, see
// particles_3d_frame.hpp) posed by pose words: the joint or node palette and morph weights at
// the step's start (which 0) and end (which 1), with Inherit Color's colour blocks. Object
// emitters (object.glsl) and Form targets (form.glsl) read them; the includer binds `texels`.
float objectWord(uint at) {return uintBitsToFloat(table[at]);}
// Inherit Color (4.2): a part's colour block (the part's spare word; particles_3d_frame.hpp) gives
// factor x vertex colour x the base-colour texel at the point's UV, in linear colour.
vec4 objectHalves(uint at) {return vec4(unpackHalf2x16(table[at]),unpackHalf2x16(table[at+1u]));}
float objectDecode(float c) {return c<=.04045?c/12.92:pow((c+.055)/1.055,2.4);}
int objectWrap(int p,int size,uint mode) {
  if(mode==33071u)return clamp(p,0,size-1);
  int period=mode==33648u?2*size:size;
  p=((p%period)+period)%period;
  return p>=size?period-1-p:p;
}
vec4 objectTexel(uint first,uint width,uint height,uint wrap,int x,int y) {
  uint at=first+uint(objectWrap(y,int(height),wrap>>16u))*width+uint(objectWrap(x,int(width),wrap&0xffffu));
  vec4 c=unpackUnorm4x8(texels[at]);
  return vec4(objectDecode(c.r),objectDecode(c.g),objectDecode(c.b),c.a);
}
// The colour at weights `w` of the vertices `v` (table indices) of `part`; negative without a block.
vec3 objectColor(uint source,uint part,uvec3 v,vec3 w) {
  uint at=source+table[source+3u]+8u*part,block=table[at+7u];
  if(block==0u)return vec3(-1);
  uint b=source+block,base=table[at];
  vec2 uv=vec2(0);vec4 tone=vec4(0);
  for(uint k=0u;k<3u;++k)if(w[k]!=0.) {
    uint vertex=b+13u+4u*(v[k]-base);
    uv+=w[k]*vec2(objectWord(vertex),objectWord(vertex+1u));tone+=w[k]*objectHalves(vertex+2u);
  }
  vec4 color=objectHalves(b)*tone;
  uint first=table[b+2u];
  if(first!=0xffffffffu) {
    uint width=table[b+3u],height=table[b+4u],wrap=table[b+5u];
    vec2 mapped=vec2(dot(vec3(objectWord(b+7u),objectWord(b+8u),objectWord(b+9u)),vec3(uv,1)),
        dot(vec3(objectWord(b+10u),objectWord(b+11u),objectWord(b+12u)),vec3(uv,1)));
    vec2 at2=mapped*vec2(float(width),float(height));
    vec4 texel;
    if(table[b+6u]==0u)texel=objectTexel(first,width,height,wrap,int(floor(at2.x)),int(floor(at2.y)));
    else {
      vec2 q=at2-.5;int x=int(floor(q.x)),y=int(floor(q.y));vec2 f=q-vec2(float(x),float(y));
      texel=mix(mix(objectTexel(first,width,height,wrap,x,y),objectTexel(first,width,height,wrap,x+1,y),f.x),
          mix(objectTexel(first,width,height,wrap,x,y+1),objectTexel(first,width,height,wrap,x+1,y+1),f.x),f.y);
    }
    color*=texel;
  }
  return max(color.rgb,vec3(0));
}
// The posing rows of vertex `v` of `part` at one end of the step under the pose words at
// `pose` (the run's, or a Volume table's reference pose), and its morph offset there.
void objectFrame(uint source,uint pose,uint part,uint v,uint which,out vec4 r0,out vec4 r1,out vec4 r2,out vec3 morph) {
  uint record=source+table[source+3u]+8u*part;
  uint base=table[record],count=table[record+1u],palette=table[record+2u],skin=table[record+3u];
  uint morphs=table[record+4u],morphCount=table[record+5u],weights=table[record+6u];
  uint paletteCount=table[pose],weightCount=table[pose+1u];
  uint weight=pose+4u+24u*paletteCount+which*weightCount+weights;
  morph=vec3(0);
  for(uint k=0u;k<morphCount;++k) {
    uint delta=source+morphs+3u*(k*count+v-base);
    morph+=objectWord(weight+k)*vec3(objectWord(delta),objectWord(delta+1u),objectWord(delta+2u));
  }
  uint matrices=pose+4u+which*12u*paletteCount;
  r0=vec4(0);r1=vec4(0);r2=vec4(0);
  if(skin==0xffffffffu) {
    uint m=matrices+12u*palette;
    r0=vec4(objectWord(m),objectWord(m+1u),objectWord(m+2u),objectWord(m+3u));
    r1=vec4(objectWord(m+4u),objectWord(m+5u),objectWord(m+6u),objectWord(m+7u));
    r2=vec4(objectWord(m+8u),objectWord(m+9u),objectWord(m+10u),objectWord(m+11u));
  } else {
    uint s=source+table[source+5u]+6u*(skin+v-base);
    for(uint j=0u;j<4u;++j) {
      float w=objectWord(s+2u+j);if(w==0.)continue;
      uint joint=(table[s+(j>>1u)]>>(16u*(j&1u)))&0xffffu,m=matrices+12u*(palette+joint);
      r0+=w*vec4(objectWord(m),objectWord(m+1u),objectWord(m+2u),objectWord(m+3u));
      r1+=w*vec4(objectWord(m+4u),objectWord(m+5u),objectWord(m+6u),objectWord(m+7u));
      r2+=w*vec4(objectWord(m+8u),objectWord(m+9u),objectWord(m+10u),objectWord(m+11u));
    }
  }
}
// Vertex `v` of `part` in the emitter-local frame at one end of the step; `normal` is its
// posed vertex normal.
vec3 objectVertex(uint source,uint pose,uint part,uint v,uint which,out vec3 normal) {
  vec4 r0,r1,r2;vec3 morph;
  objectFrame(source,pose,part,v,which,r0,r1,r2,morph);
  uint at=source+table[source+4u]+6u*v;
  vec4 point=vec4(vec3(objectWord(at),objectWord(at+1u),objectWord(at+2u))+morph,1);
  vec3 rest=vec3(objectWord(at+3u),objectWord(at+4u),objectWord(at+5u));
  normal=vec3(dot(r0.xyz,rest),dot(r1.xyz,rest),dot(r2.xyz,rest));
  return vec3(dot(r0,point),dot(r1,point),dot(r2,point));
}
