#include "card.glsl"
// Look word 2065 holds the state layout: bit 0 orientation channels (11-13), bit 1 event
// channels (inherited color 14-15), from bit 8 the first Form channel (form.glsl) or zero.
// Cards face the front without orientation.
vec4 cardOrientation(uint look,uint source){
  if((table[look+2065u]&1u)==0u)return vec4(0,0,0,1);
  return quatFromStored(vec3(uintBitsToFloat(channels[11u*p.ids.x+source]),uintBitsToFloat(channels[12u*p.ids.x+source]),
      uintBitsToFloat(channels[13u*p.ids.x+source])));
}
// Depth Fog (particles-3d.md 8.6): premultiplied `lit` of coverage `alpha` at camera depth
// `depth`, toward the system's fog (table words 32-37 after the projections). Amount 0 is off.
vec3 depthFog(vec3 lit,float alpha,float depth){
  uint f=table[p.ids.w]+32u;float amount=uintBitsToFloat(table[f+3u]);
  if(!(amount>0))return lit;
  float near=uintBitsToFloat(table[f+4u]),far=uintBitsToFloat(table[f+5u]);
  float weight=far>near?clamp((depth-near)/(far-near),0,1):float(depth>=far);
  return mix(lit,vec3(uintBitsToFloat(table[f]),uintBitsToFloat(table[f+1u]),uintBitsToFloat(table[f+2u]))*alpha,weight*amount);
}
// The share of a color Depth Fog keeps at camera depth `depth` (1 without fog).
float depthFogKeep(float depth){
  uint f=table[p.ids.w]+32u;float amount=uintBitsToFloat(table[f+3u]);
  if(!(amount>0))return 1;
  float near=uintBitsToFloat(table[f+4u]),far=uintBitsToFloat(table[f+5u]);
  return 1-amount*(far>near?clamp((depth-near)/(far-near),0,1):float(depth>=far));
}
// Identity-seeded appearance variations (look words 2062-2064). Each salt decorrelates
// one variation from the others and from the preview hash, so no value flickers.
// The includer declares `channels`, `table` and the push block `p`.
float identityUnit(uint source,uint salt){
  uint n=channels[8u*p.ids.x+source]*0x9e3779b9u^(channels[9u*p.ids.x+source]+salt);
  n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;
  return float(n>>8)*(1.0/16777216.0);
}
float sizeScale(uint look,uint source){
  return 1+uintBitsToFloat(table[look+2062u])*(2*identityUnit(source,0x632be5abu)-1);
}
float opacityScale(uint look,uint source){
  return 1-uintBitsToFloat(table[look+2063u])*identityUnit(source,0x2c1b3c6du);
}
// Rotates linear sRGB around the Oklab lightness axis by the look's Hue Variation at
// `unit`, keeping perceived lightness and chroma; neutral colours are unchanged and
// out-of-range results clamp at zero.
vec3 hueTurn(uint look,float unit,vec3 rgb){
  float range=uintBitsToFloat(table[look+2064u]);
  if(!(range>0))return rgb;
  float angle=3.14159265*range*(2*unit-1),c=cos(angle),s=sin(angle);
  vec3 lms=pow(max(rgb*mat3(vec3(.4122214708,.5363325363,.0514459929),vec3(.2119034982,.6806995451,.1073969566),
      vec3(.0883024619,.2817188376,.6299787005)),vec3(0)),vec3(1./3.));
  vec3 lab=lms*mat3(vec3(.2104542553,.7936177850,-.0040720468),vec3(1.9779984951,-2.4285922050,.4505937099),
      vec3(.0259040371,.7827717662,-.8086757660));
  lab.yz=vec2(c*lab.y-s*lab.z,s*lab.y+c*lab.z);
  lms=lab*mat3(vec3(1,.3963377774,.2158037573),vec3(1,-.1055613458,-.0638541728),vec3(1,-.0894841775,-1.2914855480));
  return max((lms*lms*lms)*mat3(vec3(4.0767416621,-3.3077115913,.2309699292),vec3(-1.2684380046,2.6097574011,-.3413193965),
      vec3(-.0041960863,-.7034186147,1.7076147010)),vec3(0));
}
vec3 hueShift(uint look,uint source,vec3 rgb){return hueTurn(look,identityUnit(source,0x297a2d39u),rgb);}
// The colour a particle's Color over Life tints: its look's Color, or a color inherited from
// a parent particle (Shape Particles, events.comp): the parent population's look Color ×
// Color over Life at the event's life share, turned by its Hue Variation unit. Resolved
// here, so editing the parent's look recolors children without resimulation.
vec3 originColor(uint look,uint source){
  vec3 own=row(look+4u).rgb;
  if((table[look+2065u]&2u)==0u)return own;
  uint parent=channels[14u*p.ids.x+source];
  if(parent==0u)return own;
  // An Image emitter's pixel colour (particles.comp): red|green halves, bit 31 set; blue.
  if((parent&0x80000000u)!=0u)return vec3(unpackHalf2x16(parent&0x7fffffffu),unpackHalf2x16(channels[15u*p.ids.x+source]).x);
  uint share=channels[15u*p.ids.x+source],origin=table[p.ids.w]+40u+(parent-1u)*2072u;
  float lifeIndex=float(share&65535u)*(255./65535.);uint lower=min(uint(lifeIndex),254u),lifeRow=origin+8u+lower*8u;
  vec4 lifeColor=mix(row(lifeRow+4u),row(lifeRow+12u),lifeIndex-float(lower));
  return hueTurn(origin,float(share>>16)*(1./65536.),row(origin+4u).rgb*lifeColor.rgb);
}
// The colour Color over Life tints: originColor, with the target colour a Form gave the particle
// (particles-3d.md 7.4) mixed in by its stored Color share.
vec3 baseColor(uint look,uint source){
  vec3 color=originColor(look,source);
  uint form=table[look+2065u]>>8;
  if(form==0u)return color;
  uint blue=channels[(form+3u)*p.ids.x+source];
  float share=float(blue>>16)*(1./65535.);
  if(share<=0.)return color;
  vec3 target=vec3(unpackHalf2x16(channels[(form+2u)*p.ids.x+source]),unpackHalf2x16(blue&65535u).x);
  return mix(color,target,share);
}
