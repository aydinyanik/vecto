// Particle shadows on the 3D Layer's surfaces (particles-3d.md 8.6, P3D-006 B). Particle images
// add light, so they cannot darken what is behind them: the one casting system the layer's
// shadow pass picks (shadow block flag 4, a layer without a casting Gaussian Splat capture) stores
// in its coverage image's second channel how much the layer's particle shadow grid darkens the
// Shadow Catcher or mesh behind each pixel, and its draw composes that as black over the layer
// before its own image. Needs tiles.comp (table, row, surfaceAt, surfaceExcluded, splitActive),
// lighting.glsl, particle_shadow_grid.glsl and particle_lighting.glsl (particleShadowBlock).
//
// The surfaces section (shadow block word 28), positions and normals in grid space (absolute 3D
// Layer coordinates):
//   0     Area Lights (uint, in the grid's light order)   1 catchers (uint, at most 4)
//   2     metres per layer unit                            3 spare
//   4+20k catcher k: centre, unit normal, unit u, unit v, half width, half height, Opacity
//   84+20i Area Light i (lighting.glsl's record)
const uint kSurfaceCatchers=4u,kSurfaceLights=84u;
uint particleSurfaceSection(){
  uint block=particleShadowBlock();
  return block!=0u && (table[block+3u]&4u)!=0u?table[block+28u]:0u;
}
// The grid-space point of output pixel position `pixel` (pixel units) at camera depth `depth`:
// the sim-world point whose projection rows give that pixel and depth, through the shadow
// block's sim world -> grid rows.
vec3 particleSurfacePoint(vec2 pixel,float depth){
  uint projection=table[p.ids.w],block=particleShadowBlock();
  vec4 r0=row(projection),r1=row(projection+4u),r2=row(projection+8u),r3=row(projection+12u);
  vec2 ndc=2*pixel/vec2(p.extent.xy)-1;
  mat3 rows=transpose(mat3((r0-ndc.x*r2).xyz,(r1-ndc.y*r2).xyz,r3.xyz));
  vec3 rhs=vec3(-(r0.w-ndc.x*r2.w),-(r1.w-ndc.y*r2.w),depth-r3.w);
  vec4 world=vec4(inverse(rows)*rhs,1);
  return vec3(dot(row(block+4u),world),dot(row(block+8u),world),dot(row(block+12u),world));
}
// The share of the Area Lights' light the particle grid blocks at grid point `at` of a surface
// facing `normal`, turned toward the camera (against `ray`), each light weighted by its
// irradiance there, as splat.glsl's splatBlockedShare darkens surfaces. Final output (sampled,
// metadata word 29) reads the panel's penumbra with four taps; interactive frames one filtered tap.
float particleBlockedShare(uint section,vec3 at,vec3 normal,vec3 ray){
  if(dot(normal,ray)>0)normal=-normal;
  float metres=lightingWord(section+2u),lit=0,blocked=0;
  int taps=work[29]!=0u?4:1;
  const vec3 luminance=vec3(.2126,.7152,.0722);
  for(uint l=0u;l<table[section];++l){
    vec3 toward;
    float light=dot(areaLight(section+kSurfaceLights+20u*l,metres,at,toward),luminance)*max(dot(normal,toward),0);
    if(!(light>0))continue;
    lit+=light;
    blocked+=light*(1-particleShadow(l,at,0.,taps));
  }
  return lit>0?clamp(blocked/lit,0,1):0;
}
// The darkening of the surface behind full-resolution pixel `pixel`: the nearest Shadow Catcher
// (ray cast, scaled by its Opacity) in front of any mesh, else, in a split plan, the mesh at the
// surface depth (its normal from the neighbouring depths; a mesh with Receive Shadows off is left
// as it is). 0 for every other system.
float particleSurfaceShadow(uvec2 pixel){
  uint section=particleSurfaceSection();
  if(section==0u)return 0;
  float depth=splitActive()?surfaceAt(ivec2(pixel)):uintBitsToFloat(0x7f800000u);
  if(isnan(depth))depth=uintBitsToFloat(0x7f800000u);
  vec2 centre=vec2(pixel)+.5;
  // The camera ray through the pixel, linear in camera depth.
  vec3 origin=particleSurfacePoint(centre,0),ray=particleSurfacePoint(centre,1)-origin;
  int nearest=-1;
  float hit=depth;
  for(uint k=0u;k<min(table[section+1u],4u);++k){
    uint c=section+kSurfaceCatchers+20u*k;
    vec3 n=lightingWord3(c+3u);
    float facing=dot(n,ray);
    if(abs(facing)<1e-20)continue;
    float d=dot(n,lightingWord3(c)-origin)/facing;
    if(!(d>p.clip.x) || !(d<hit))continue;
    vec3 q=origin+ray*d-lightingWord3(c);
    if(abs(dot(q,lightingWord3(c+6u)))>lightingWord(c+12u) || abs(dot(q,lightingWord3(c+9u)))>lightingWord(c+13u))continue;
    nearest=int(k);
    hit=d;
  }
  if(nearest>=0){
    uint c=section+kSurfaceCatchers+20u*uint(nearest);
    return lightingWord(c+14u)*particleBlockedShare(section,origin+ray*hit,lightingWord3(c+3u),ray);
  }
  if(isinf(depth) || surfaceExcluded(ivec2(pixel)))return 0;
  vec3 at=particleSurfacePoint(centre,depth);
  vec3 edge[2];
  for(int k=0;k<2;++k){
    ivec2 offset=k==0?ivec2(1,0):ivec2(0,1);
    float ahead=surfaceAt(ivec2(pixel)+offset),behind=surfaceAt(ivec2(pixel)-offset);
    // The neighbour on the same surface: the nearer depth of the two sides.
    bool forward=abs(ahead-depth)<=abs(behind-depth);
    float other=forward?ahead:behind;
    if(isinf(other) || isnan(other))return 0;
    edge[k]=(particleSurfacePoint(centre+vec2(forward?offset:-offset),other)-at)*(forward?1.:-1.);
  }
  vec3 normal=cross(edge[0],edge[1]);
  float length2=dot(normal,normal);
  if(!(length2>0))return 0;
  return particleBlockedShare(section,at,normal*inversesqrt(length2),ray);
}
