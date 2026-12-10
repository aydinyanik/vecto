// The 3D Layer's particle shadow grid (particles-3d.md 8.6, P3D-006 B): one light-space deep
// opacity grid per lit Area Light, rebuilt every frame from every casting particle system of the
// layer (particle_shadow.comp) and read by lit particles (tiles.comp). The includer declares a
// buffer `shadows`. Points are in grid space: absolute 3D Layer coordinates (a system's
// origin-relative point plus its shadow block's offset). Words:
// The buffer holds up to three such grids ("layers"), each a header and its columns: the particle
// layer at word 0; when word 4 is not 0, a copy of the 3D Layer's Gaussian Splat grid
// (gaussian-splats.md 7) at that word, so particles read both; when word 5 is not 0, the
// layer's solid layer (particleSolidShadow below). Header words, from its base:
//   0     lights with a grid (L, at most 16)   1 columns per side (R)   2 depth slices (D)
//   3     first column word (absolute)          4 the splat layer's base (layer 0 only; 0: none)
//   5     the solid layer's base (layer 0 only; 0: none)
//   8+40i light i:
//     0-2   apex                3 orthographic (uint)
//     4-5   x and y at column 0 (projected: divided by depth unless orthographic)
//     6-7   columns per x and y unit         8 depth at slice 0     9 slices per depth unit
//     10    1 once the frame is fitted       11 the panel's depth from the apex
//     12-14 emission axis   15-17 u   18-20 v   21-22 panel half width and height
//     24-29 casters' bounds as ordered-float maxima of +x, -x, +y, -y, +depth, -depth
//     30    1 when a caster lies at or behind a perspective apex
//     31    the widest caster's sigma (layer units, ordered float maximum)
// Each column holds D + 1 words: deposits add fixed-point optical depth per slice, then the
// column becomes its exclusive running sum (float): word k is the optical depth in front of
// slice k, word D the column's total.
const uint kParticleShadowLight=8u,kParticleShadowStride=40u;
const float kParticleShadowFixed=65536.;
uint particleShadowLights(uint base){return shadows[base];}
uint particleShadowRes(uint base){return shadows[base+1u];}
uint particleShadowSlices(uint base){return shadows[base+2u];}
float particleShadowWord(uint at){return uintBitsToFloat(shadows[at]);}
vec3 particleShadowWord3(uint at){return vec3(particleShadowWord(at),particleShadowWord(at+1u),particleShadowWord(at+2u));}
uint particleShadowFrame(uint base,uint light){return base+kParticleShadowLight+kParticleShadowStride*light;}
uint particleShadowColumn(uint base,uint light,uint x,uint y){
  uint res=particleShadowRes(base);
  return shadows[base+3u]+((light*res+y)*res+x)*(particleShadowSlices(base)+1u);
}
// Grid-space point `at` in light `light`'s fitted grid: columns x, y and slice z (cell centres
// at +0.5), and w its depth along the emission axis (1 when orthographic); w < 0 outside.
vec4 particleShadowCell(uint base,uint light,vec3 at){
  uint frame=particleShadowFrame(base,light);
  if(shadows[frame+10u]==0u)return vec4(0,0,0,-1);
  vec3 q=at-particleShadowWord3(frame);
  float depth=dot(q,particleShadowWord3(frame+12u));
  vec2 xy=vec2(dot(q,particleShadowWord3(frame+15u)),dot(q,particleShadowWord3(frame+18u)));
  bool orthographic=shadows[frame+3u]!=0u;
  if(!orthographic){
    if(!(depth>0))return vec4(0,0,0,-1);
    xy/=depth;
  }
  vec2 cell=(xy-vec2(particleShadowWord(frame+4u),particleShadowWord(frame+5u)))*
      vec2(particleShadowWord(frame+6u),particleShadowWord(frame+7u));
  return vec4(cell,(depth-particleShadowWord(frame+8u))*particleShadowWord(frame+9u),orthographic?1:depth);
}
// One cell's side lengths in layer units at depth `w` (particleShadowCell's w).
vec2 particleShadowCellSize(uint base,uint light,float w){
  uint frame=particleShadowFrame(base,light);
  return vec2(1/particleShadowWord(frame+6u),1/particleShadowWord(frame+7u))*(shadows[frame+3u]!=0u?1:w);
}
// The optical depth of column `column` in front of slice position `z`.
float particleShadowColumnDepth(uint base,uint column,float z){
  float slices=float(particleShadowSlices(base));
  z=clamp(z,0,slices);
  uint k=min(uint(z),particleShadowSlices(base)-1u);
  return mix(particleShadowWord(column+k),particleShadowWord(column+k+1u),z-float(k));
}
// The transmittance at grid position `xy` in front of slice position `z`: bilinear between the
// four nearest columns' transmittance (filtering transmittance keeps opaque edges one column
// wide); outside the grid nothing casts.
float particleShadowVisibilityAt(uint base,uint light,vec2 xy,float z){
  vec2 f=xy-.5;
  ivec2 corner=ivec2(floor(f));
  vec2 t=f-vec2(corner);
  int res=int(particleShadowRes(base));
  float visible=0;
  for(int k=0;k<4;++k){
    ivec2 column=corner+ivec2(k&1,k>>1);
    float weight=((k&1)!=0?t.x:1-t.x)*((k>>1)!=0?t.y:1-t.y);
    if(any(lessThan(column,ivec2(0))) || any(greaterThanEqual(column,ivec2(res)))){visible+=weight;continue;}
    visible+=weight*exp(-particleShadowColumnDepth(base,particleShadowColumn(base,light,uint(column.x),uint(column.y)),z));
  }
  return visible;
}
// The slice where column `at`'s optical depth first reaches half its value in front of slice
// position `z`: the blockers' depth there; -1 without blockers.
float particleShadowBlocker(uint base,uint light,ivec2 at,float z){
  int res=int(particleShadowRes(base));
  if(any(lessThan(at,ivec2(0))) || any(greaterThanEqual(at,ivec2(res))))return -1;
  uint column=particleShadowColumn(base,light,uint(at.x),uint(at.y));
  float half_=.5*particleShadowColumnDepth(base,column,z);
  if(half_<.025)return -1;
  uint low=0u,high=min(uint(max(z,0.))+1u,particleShadowSlices(base));
  while(low<high){
    uint middle=(low+high)/2u;
    if(particleShadowWord(column+middle)>=half_)high=middle;else low=middle+1u;
  }
  return float(low);
}
// The share of light `light` reaching grid-space point `at` of a particle of radius `lift`
// (layer units): read in front of the particle by its radius and one slice, so its own deposit
// does not shadow it, over a disc of `taps` taps whose width is the panel's penumbra at the
// blockers in the centre column (gaussian-splats.md 7, as splats read the splat grid).
float particleShadowLayer(uint base,uint light,vec3 at,float lift,int taps){
  if(light>=particleShadowLights(base))return 1;
  uint frame=particleShadowFrame(base,light);
  if(shadows[frame+10u]==0u)return 1;
  bool orthographic=shadows[frame+3u]!=0u;
  vec3 toward=orthographic?-particleShadowWord3(frame+12u):particleShadowWord3(frame)-at;
  if(length(toward)>0)at+=normalize(toward)*lift;
  vec4 cell=particleShadowCell(base,light,at);
  if(cell.w<0)return 1;
  float z=cell.z-1;
  float radius=.5;
  // One tap reads a filtered column (interactive); more widen to the panel's penumbra.
  if(!orthographic && taps>1){
    // The panel's penumbra at the blockers in its own column; without a blocker there, a
    // filtered read (it may sit at a shadow's edge).
    float slice=particleShadowBlocker(base,light,ivec2(floor(cell.xy)),z);
    if(slice>=0){
      float perUnit=particleShadowWord(frame+9u),nearest=particleShadowWord(frame+8u);
      float panel=particleShadowWord(frame+11u);
      float extent=max(particleShadowWord(frame+21u),particleShadowWord(frame+22u));
      float blocker=nearest+slice/perUnit,receiver=cell.w;
      float columnsPerUnit=min(particleShadowWord(frame+6u),particleShadowWord(frame+7u))/receiver;
      float penumbra=extent*max(receiver-blocker,0.)/max(blocker-panel,1e-3*receiver);
      radius=clamp(penumbra*columnsPerUnit,.5,8.);
    }
  }
  float visible=0;
  for(int k=0;k<taps;++k){
    float angle=2.399963229728653*float(k),reach=radius*sqrt((float(k)+.5)/float(taps));
    visible+=particleShadowVisibilityAt(base,light,cell.xy+reach*vec2(cos(angle),sin(angle)),z);
  }
  return visible/float(taps);
}
// The share of light `light` reaching grid-space point `at` of a particle through both layers:
// the particle shadows and the copied splat shadows.
float particleShadow(uint light,vec3 at,float lift,int taps){
  float visible=particleShadowLayer(0u,light,at,lift,taps);
  return shadows[4]!=0u && visible>0?visible*particleShadowLayer(shadows[4],light,at,lift,taps):visible;
}
// Solids casting onto particles (P3D-006 C): when word 5 of the particle layer is not 0, a solid
// layer sits at that word (solid_shadow.comp). Its header is a layer header with no slices
// (word 2 is 0) whose frames put depth 0 at slice 0 at one slice per depth unit, so a cell's z
// is its depth along the emission axis; each column holds one word, the nearest solid's depth
// along that axis in the column (+infinity: none).
float particleSolidDepth(uint base,uint light,ivec2 column){
  int res=int(particleShadowRes(base));
  if(any(lessThan(column,ivec2(0))) || any(greaterThanEqual(column,ivec2(res))))return uintBitsToFloat(0x7f800000u);
  return uintBitsToFloat(shadows[particleShadowColumn(base,light,uint(column.x),uint(column.y))]);
}
// The share of the four columns nearest grid position `xy` (bilinear) whose solid lies beyond
// `depth`: hard solid edges filter to one column, as the particle layer's do.
float particleSolidVisibilityAt(uint base,uint light,vec2 xy,float depth){
  vec2 f=xy-.5;
  ivec2 corner=ivec2(floor(f));
  vec2 t=f-vec2(corner);
  float visible=0;
  for(int k=0;k<4;++k){
    float weight=((k&1)!=0?t.x:1-t.x)*((k>>1)!=0?t.y:1-t.y);
    if(depth<particleSolidDepth(base,light,corner+ivec2(k&1,k>>1)))visible+=weight;
  }
  return visible;
}
// The share of light `light` reaching grid-space point `at` of a particle of radius `lift` past
// the layer's solids, read in front of the particle by its radius. More than one tap widens the
// read to the panel's penumbra at the mean depth of the blocking solids in a small search
// window around it (final output); one tap is a filtered read (interactive).
float particleSolidShadow(uint base,uint light,vec3 at,float lift,int taps){
  if(light>=particleShadowLights(base))return 1;
  uint frame=particleShadowFrame(base,light);
  if(shadows[frame+10u]==0u)return 1;
  bool orthographic=shadows[frame+3u]!=0u;
  vec3 toward=orthographic?-particleShadowWord3(frame+12u):particleShadowWord3(frame)-at;
  if(length(toward)>0)at+=normalize(toward)*lift;
  vec4 cell=particleShadowCell(base,light,at);
  if(cell.w<0)return 1;
  // A thousandth of the depth in front of the solid, so a particle touching it stays lit.
  float depth=cell.z*(1-1e-3);
  float radius=.5;
  if(!orthographic && taps>1){
    float blockers=0,count=0;
    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
      float solid=particleSolidDepth(base,light,ivec2(floor(cell.xy))+4*ivec2(x,y));
      if(solid<depth){blockers+=solid;count+=1;}
    }
    if(count>0){
      float blocker=blockers/count,receiver=cell.w,panel=particleShadowWord(frame+11u);
      float extent=max(particleShadowWord(frame+21u),particleShadowWord(frame+22u));
      float columnsPerUnit=min(particleShadowWord(frame+6u),particleShadowWord(frame+7u))/receiver;
      float penumbra=extent*max(receiver-blocker,0.)/max(blocker-panel,1e-3*receiver);
      radius=clamp(penumbra*columnsPerUnit,.5,8.);
    }
  }
  float visible=0;
  for(int k=0;k<taps;++k){
    float angle=2.399963229728653*float(k),reach=radius*sqrt((float(k)+.5)/float(taps));
    visible+=particleSolidVisibilityAt(base,light,cell.xy+reach*vec2(cos(angle),sin(angle)),depth);
  }
  return visible/float(taps);
}
// What a lit particle receives: particleShadow() and the solid layer. Shadow Catchers and meshes
// darkened by the particle layers read particleShadow() alone: their renderer shadows them by
// solids itself.
float particleLitShadow(uint light,vec3 at,float lift,int taps){
  float visible=particleShadow(light,at,lift,taps);
  return shadows[5]!=0u && visible>0?visible*particleSolidShadow(shadows[5],light,at,lift,taps):visible;
}
