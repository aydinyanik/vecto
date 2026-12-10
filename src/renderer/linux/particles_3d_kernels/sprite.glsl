// Sprite and Oriented Sprite artwork (particles-3d.md 8.3) from the mip-mapped atlas that
// particles_3d_sprites.cpp builds. The includer declares `atlas` (uint header words),
// `spriteImages` (one sampler2DArray per edge class), `table`, `channels`, the push block `p`
// and the identityUnit helper (appearance.glsl).
// Header: word 0 slot count; slot k at 4 + 8k: edge class, frame count, edge (texels, a
// power of two), levels, timing, frame rate bits, first layer in its class image, spare.
// Each frame is one layer of linear premultiplied RGBA with every level down to one texel.
uint spriteHeader(uint slot,uint k){return atlas[4u+8u*slot+k];}
// The frame a particle of `source` shows at `age` (Particle3DSpriteTiming order).
uint spriteFrame(uint slot,uint source,float age,float life){
  uint count=spriteHeader(slot,1u),timing=spriteHeader(slot,4u);
  if(count<=1u)return 0u;
  float rate=uintBitsToFloat(spriteHeader(slot,5u)),played=floor(max(age,0)*rate);
  uint random=min(uint(identityUnit(source,0x1b873593u)*float(count)),count-1u);
  if(timing==0u)return uint(min(played,float(count-1u)));
  if(timing==1u)return uint(mod(played,float(count)));
  if(timing==2u)return uint(mod(played+float(random),float(count)));
  if(timing==3u)return random;
  return min(uint(clamp(age/max(life,1e-10),0,1)*float(count)),count-1u);
}
// The atlas slot plus one of the Sprite a particle of `source` shows with look `look`, zero
// without artwork. Look word 2066 is the first slot of the look's Sprites plus one, word 2070
// their count with Random Pick in bit 31, word 2071 the Seed: Iterate cycles them in birth
// order (identity low word), Random picks one from the identity and Seed.
uint spriteSlot(uint look,uint source){
  uint first=table[look+2066u],pick=table[look+2070u],count=pick&0x7fffffffu;
  if(first==0u || count<=1u)return first;
  if((pick>>31u)==0u)return first+channels[8u*p.ids.x+source]%count;
  return first+min(uint(identityUnit(source,0x6a09e667u+table[look+2071u])*float(count)),count-1u);
}
// Hardware trilinear sample of edge class `image` at `uv` ([0,1] spans the square) on
// `layer`; the sampler's transparent border filters the square's edge like its interior.
vec4 spriteFetch(uint image,vec3 at,float lod){
  switch(image){
    case 0u:return textureLod(spriteImages[0],at,lod);
    case 1u:return textureLod(spriteImages[1],at,lod);
    case 2u:return textureLod(spriteImages[2],at,lod);
    case 3u:return textureLod(spriteImages[3],at,lod);
    case 4u:return textureLod(spriteImages[4],at,lod);
    case 5u:return textureLod(spriteImages[5],at,lod);
    case 6u:return textureLod(spriteImages[6],at,lod);
    default:return textureLod(spriteImages[7],at,lod);
  }
}
// Per-particle sampling setup for a square with screen half axes `axes`, frame `frame` of
// atlas slot `slot`: inverse axes, level, taps, the tap step and the packed taps / edge class
// / layer. The level follows the pixel footprint (the one-pixel box widened by the depth of
// field Gaussian `sigma` as a box of equal variance) across the minor axis, with up to four
// taps along the major axis, so magnified art stays sharp and minified, tilted or defocused
// art is prefiltered. False for a degenerate square.
bool spritePrepare(mat2 axes,float sigma,uint slot,uint frame,out mat2 inv,out float lod,out vec2 along,out uint packed){
  inv=mat2(0);lod=0;along=vec2(0);packed=0u;
  if(abs(determinant(axes))<1e-12)return false;
  inv=inverse(axes);
  uint edge=spriteHeader(slot,2u),levels=spriteHeader(slot,3u);
  float widen=sqrt(1+12*sigma*sigma),texels=.5*float(edge)*widen;
  float lx=length(inv[0])*texels,ly=length(inv[1])*texels;
  float major=max(lx,ly),minor=max(min(lx,ly),1e-6),taps=min(ceil(major/minor),4.);
  lod=clamp(log2(max(major/taps,1e-6)),0,float(levels-1u));
  along=(lx>=ly?inv[0]:inv[1])*widen;
  packed=uint(taps)|(spriteHeader(slot,0u)<<3u)|((spriteHeader(slot,6u)+frame)<<6u);
  return true;
}
// Premultiplied artwork colour at pixel offset `q` from a spritePrepare setup.
vec4 spriteSampleAt(vec2 q,mat2 inv,float lod,vec2 along,uint packed){
  uint taps=packed&7u,image=(packed>>3u)&7u;float layer=float(packed>>6u);
  vec2 local=inv*q;vec4 sum=vec4(0);
  for(uint k=0u;k<taps;++k)sum+=spriteFetch(image,vec3((local+along*((float(k)+.5)/float(taps)-.5))*.5+.5,layer),lod);
  return taps==0u?vec4(0):sum/float(taps);
}
// Premultiplied artwork colour at pixel offset `q` of a square with screen half axes `axes`,
// frame `frame` of atlas slot `slot`.
vec4 spriteSample(vec2 q,mat2 axes,float sigma,uint slot,uint frame){
  mat2 inv;float lod;vec2 along;uint packed;
  return spritePrepare(axes,sigma,slot,frame,inv,lod,along,packed)?spriteSampleAt(q,inv,lod,along,packed):vec4(0);
}
