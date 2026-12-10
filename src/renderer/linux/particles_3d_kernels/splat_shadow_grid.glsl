// The light-space opacity grid of Gaussian Splat shadows (gaussian-splats.md 7, GS-005), shared
// by its builder (splat_shadow.comp) and its readers (splat.glsl, tiles.comp). Needs `table`
// and `live`, and splat_records.glsl. Table words (splat.glsl lists the rest):
//   436   shadows (uint bits: 1 Cast Shadows built a grid, 2 Receive Shadows, 4 surfaces receive)
//   437   grid base word in `live`    438 columns per side (R)    439 depth slices (D)
//   440   lights with a grid (the first table[97] lights, at most 16)
//   441   depth bias (slices)         442 receiver normal offset (cells)
//   444+12i light i's grid frame: apex (origin-relative layer), orthographic (uint), x and y at
//         column 0, columns per x and y unit, depth at slice 0, slices per unit. Projected
//         x, y are the apex-relative point on the light's u, v axes, divided by its depth along
//         the emission axis unless orthographic; word 10 is 1 when the light has a grid, word 11
//         the panel's depth from the apex.
//   636   Shadow Catchers (uint, at most 4)
//   640+20i catcher i: centre (origin-relative layer), unit normal, unit u, unit v, half width,
//         half height, Opacity
// Each grid column holds D + 1 words: the builder adds fixed-point optical depth per slice
// (1/65536 units), then turns the column into its exclusive running sum (float), so word k is
// the optical depth in front of slice k and word D the column's total.
const float kShadowFixed=65536.;
uint shadowRes(){return table[438];}
uint shadowSlices(){return table[439];}
uint shadowLights(){return table[440];}
uint shadowColumn(uint light,uint x,uint y){
  return table[437]+((light*shadowRes()+y)*shadowRes()+x)*(shadowSlices()+1u);
}
// Layer point `at` (origin-relative) in light `light`'s grid: columns x, y and slice z (cell
// centres at +0.5), and w its depth along the emission axis (layer units; no grid in front of
// the apex when w <= 0 under a perspective frame).
vec4 shadowCell(uint light,vec3 at){
  uint frame=444u+12u*light,axes=116u+20u*light;
  if(table[frame+10u]==0u)return vec4(0,0,0,-1);
  vec3 q=at-splatTable3(frame);
  float depth=dot(q,splatTable3(axes+3u));
  vec2 xy=vec2(dot(q,splatTable3(axes+6u)),dot(q,splatTable3(axes+9u)));
  bool orthographic=table[frame+3u]!=0u;
  if(!orthographic){
    if(!(depth>0))return vec4(0,0,0,-1);
    xy/=depth;
  }
  vec2 cell=(xy-vec2(splatTable(frame+4u),splatTable(frame+5u)))*vec2(splatTable(frame+6u),splatTable(frame+7u));
  return vec4(cell,(depth-splatTable(frame+8u))*splatTable(frame+9u),orthographic?1:depth);
}
// One cell's side lengths in layer units at depth `w` (shadowCell's w).
vec2 shadowCellSize(uint light,float w){
  uint frame=444u+12u*light;
  return vec2(1/splatTable(frame+6u),1/splatTable(frame+7u))*(table[frame+3u]!=0u?1:w);
}
// The optical depth of column `column` in front of slice position `z` (boundary units).
float shadowColumnDepth(uint column,float z){
  float slices=float(shadowSlices());
  z=clamp(z,0,slices);
  uint k=min(uint(z),shadowSlices()-1u);
  float a=uintBitsToFloat(live[column+k]),b=uintBitsToFloat(live[column+k+1u]);
  return mix(a,b,z-float(k));
}
// The transmittance at grid position `xy` (columns) in front of slice position `z`: bilinear
// between the four nearest columns' transmittance; outside the grid nothing casts. Filtering
// the transmittance, not the optical depth, keeps an opaque blocker's edge a one-column ramp:
// interpolated optical depth of an opaque column crosses 1 within a sliver of a column, so its
// edge followed the column grid as a staircase on large receivers.
float shadowVisibilityAt(uint light,vec2 xy,float z){
  vec2 f=xy-.5;
  ivec2 base=ivec2(floor(f));
  vec2 t=f-vec2(base);
  int res=int(shadowRes());
  float visible=0;
  for(int k=0;k<4;++k){
    ivec2 column=base+ivec2(k&1,k>>1);
    float weight=((k&1)!=0?t.x:1-t.x)*((k>>1)!=0?t.y:1-t.y);
    if(any(lessThan(column,ivec2(0))) || any(greaterThanEqual(column,ivec2(res)))){visible+=weight;continue;}
    visible+=weight*exp(-shadowColumnDepth(shadowColumn(light,uint(column.x),uint(column.y)),z));
  }
  return visible;
}
// The slice where grid column `at`'s optical depth first reaches half its value in front of
// slice position `z`: the depth of the blockers there; -1 without blockers.
float shadowColumnBlocker(uint light,ivec2 at,float z){
  int res=int(shadowRes());
  if(any(lessThan(at,ivec2(0))) || any(greaterThanEqual(at,ivec2(res))))return -1;
  uint column=shadowColumn(light,uint(at.x),uint(at.y));
  float half_=.5*shadowColumnDepth(column,z);
  if(half_<.025)return -1;
  uint low=0u,high=min(uint(max(z,0.))+1u,shadowSlices());
  while(low<high){
    uint middle=(low+high)/2u;
    if(uintBitsToFloat(live[column+middle])>=half_)high=middle;else low=middle+1u;
  }
  return float(low);
}
// The blockers' slice at grid position `xy`: the column under it, or `interpolated` bilinearly
// over the four nearest columns that hold blockers. A surface receiver spans many pixels per
// column, where a per-column blocker depth steps the penumbra width at every column edge.
float shadowBlockerSlice(uint light,vec2 xy,float z,bool interpolated){
  if(!interpolated)return shadowColumnBlocker(light,ivec2(floor(xy)),z);
  vec2 f=xy-.5;
  ivec2 base=ivec2(floor(f));
  vec2 t=f-vec2(base);
  float slice=0,weights=0;
  for(int k=0;k<4;++k){
    float found=shadowColumnBlocker(light,base+ivec2(k&1,k>>1),z);
    if(found<0)continue;
    float weight=((k&1)!=0?t.x:1-t.x)*((k>>1)!=0?t.y:1-t.y);
    slice+=weight*found;weights+=weight;
  }
  return weights>0?slice/weights:-1;
}
// The light's transmittance at layer point `at` facing `normal` (a receiver splat or surface).
// Biases keep a receiver out of its own shadow: a normal offset of word 442 columns toward the
// light, and a depth bias of word 441 slices plus the depth a tilted surface spans over about
// a column and a half (the reach of the bilinear deposit and read); a splat deposits into its
// own slice, which the one-slice bias leaves out. The Area Light's size
// softens the edge (percentage-closer soft shadows): the blockers' depth, searched over the
// widest penumbra the panel can cast, sets the penumbra by similar triangles, and `taps` taps
// over it average the transmittance (4 for a splat, whose neighbours overlap it, 8 for a
// surface pixel); a collimated light keeps a sharp edge.
float shadowTransmittance(uint light,vec3 at,vec3 normal,int taps){
  vec4 cell=shadowCell(light,at);
  if(cell.w<0)return 1;
  uint frame=444u+12u*light,axes=116u+20u*light;
  bool orthographic=table[frame+3u]!=0u;
  vec3 toward=orthographic?-splatTable3(axes+3u):splatTable3(frame)-at;
  toward=normalize(toward);
  if(dot(normal,toward)<0)normal=-normal;
  vec2 size=shadowCellSize(light,cell.w);
  float column=max(size.x,size.y);
  at+=normal*splatTable(442u)*column;
  cell=shadowCell(light,at);
  if(cell.w<0)return 1;
  float facing=clamp(dot(normal,toward),.05,1.);
  float slope=min(sqrt(1-facing*facing)/facing,8.);
  float perUnit=splatTable(frame+9u);
  float z=cell.z-.5-splatTable(441u)-1.5*slope*column*perUnit;
  float radius=.5;
  if(!orthographic){
    // Depths from the apex: receiver, panel and the grid's first slice.
    float receiver=cell.w,panel=splatTable(frame+11u),nearest=splatTable(frame+8u);
    float extent=max(splatTable(axes+12u),splatTable(axes+13u));
    float columnsPerUnit=min(splatTable(frame+6u),splatTable(frame+7u))/receiver;
    float search=min(extent*max(receiver-nearest,0.)/max(nearest-panel,1e-3*receiver)*columnsPerUnit,8.);
    float blockers=0,found=0;
    for(int k=0;k<5;++k){
      vec2 tap=k==0?vec2(0):search*.5*vec2((k&1)!=0?1:-1,(k&2)!=0?1:-1);
      float slice=shadowBlockerSlice(light,cell.xy+tap,z,taps>4);
      if(slice>=0){blockers+=slice;found+=1;}
    }
    if(found==0)return 1;
    float blocker=nearest+blockers/found/perUnit;
    float penumbra=extent*max(receiver-blocker,0.)/max(blocker-panel,1e-3*receiver);
    radius=clamp(penumbra*columnsPerUnit,.5,8.);
  }
  float visible=0;
  for(int k=0;k<taps;++k){
    float angle=2.399963229728653*float(k),reach=radius*sqrt((float(k)+.5)/float(taps));
    visible+=shadowVisibilityAt(light,cell.xy+reach*vec2(cos(angle),sin(angle)),z);
  }
  return visible/float(taps);
}
