// Lit particles (particles-3d.md 8.6), in the projection stage of tiles.comp. Needs `table`,
// lighting.glsl and quaternion.glsl. Table word 38 after the projections holds the lighting
// block's offset (0: no population is lit); particles_3d_simulate.cpp writes it:
//   0-11  sim world -> origin-relative layer rows    12-23 the same for local-space state
//   24-26 camera position (layer)  27 orthographic (uint)  28-30 camera forward
//   31-33 camera axis along +x pixels  34-36 camera axis along +y pixels
//   37    metres per layer unit  38 Area Lights (uint)  39 the per-look words' offset (uint)
//   40-69 environment record (lighting.glsl)
//   70-81 the environment's constant and linear irradiance in layer space (rgb, then the
//         x, y, z gradient of each channel)
//   84+20i Area Light i
// Per look (four words at word 39's offset + 4 * population): Light Response, Roundness,
// Translucency, spare.
uint particleLightingBlock(){return splatMode()?0u:table[table[p.ids.w]+38u];}
// Shadows (8.6, P3D-006 B): table word 39 after the projections holds the system's shadow block
// (0: it neither casts nor reads the 3D Layer's particle grid); particles_3d_shadows.cpp writes it:
//   0-2   origin: an origin-relative layer point plus this is grid space
//   3     flags (uint bits: 1 a population casts, 2 a population reads, 4 it darkens surfaces)
//   4-15  sim world -> grid-space rows   16-27 the same for local-space state
//   28    the surfaces section's offset (particle_surface_shadow.glsl; 0: none)   29-31 spare
//   32+2i population i: Shadow Density when it casts (0: it does not), 1 when it reads
uint particleShadowBlock(){return splatMode()?0u:table[table[p.ids.w]+39u];}
// The lit color of a particle. `color` is its own linear color (intensity and Sprite tint
// applied); `plane` (Cards, Oriented Sprites) lights it by its plane normal `planeNormal`
// (sim space), otherwise it faces the camera, and `disc` (Streaks and motion-blurred Looks)
// keeps it a flat disc. Returns the constant part; `lobe` and `direction` are the sphere's
// directional part, lobe * max(dot(n, direction), 0) for a pixel normal n in the impostor
// frame (x and y along the image, z toward the camera). Zero lobe: no per-pixel lighting.
vec3 particleLit(uint block,uint population,bool local,vec3 position,vec3 color,bool plane,vec3 planeNormal,bool disc,
    float lift,out vec3 lobe,out vec3 direction){
  lobe=vec3(0);direction=vec3(0,0,1);
  uint look=table[block+39u]+4u*population;
  float response=lightingWord(look);
  if(!(response>0))return color;
  float roundness=clamp(lightingWord(look+1u),0,1),translucency=clamp(lightingWord(look+2u),0,1);
  uint rows=block+(local?12u:0u);
  vec4 point=vec4(position,1);
  vec3 at=vec3(dot(row(rows),point),dot(row(rows+4u),point),dot(row(rows+8u),point));
  vec3 toCamera=table[block+27u]!=0u?-lightingWord3(block+28u):lightingWord3(block+24u)-at;
  vec3 v=length(toCamera)>0?normalize(toCamera):vec3(0,0,-1);
  vec3 n=v;
  if(plane){
    // Lit two-sided, like a thin sheet: the side toward the camera.
    vec3 turned=vec3(dot(row(rows).xyz,planeNormal),dot(row(rows+4u).xyz,planeNormal),dot(row(rows+8u).xyz,planeNormal));
    if(length(turned)>0)n=normalize(turned);
    if(dot(n,v)<0)n=-n;
  }
  if(plane || disc)roundness=0;
  // Light on the side facing `n` and through it from behind, and the first two spherical
  // harmonic bands of the incident light (c0 + c1 . n per channel) for the sphere.
  vec3 front=environmentIrradiance(block+40u,n),back=environmentIrradiance(block+40u,-n);
  vec3 c0=lightingWord3(block+70u),c1r=lightingWord3(block+73u),c1g=lightingWord3(block+76u),c1b=lightingWord3(block+79u);
  float metres=lightingWord(block+37u);
  // The particle's grid-space centre when its population reads the layer's particle shadows;
  // `lift` (its radius, layer units) keeps its own deposit from shadowing it.
  uint shadow=particleShadowBlock();
  bool receives=shadow!=0u && table[shadow+33u+2u*population]!=0u;
  vec3 grid=at+lightingWord3(shadow);
  for(uint k=0u;k<table[block+38u];++k){
    vec3 l;
    vec3 irradiance=areaLight(block+84u+20u*k,metres,at,l);
    if(!any(greaterThan(irradiance,vec3(0))))continue;
    // Final output (sampled, metadata word 29) reads the penumbra with four taps; interactive
    // frames one filtered tap.
    if(receives)irradiance*=particleLitShadow(k,grid,lift,work[29]!=0u?4:1);
    if(!any(greaterThan(irradiance,vec3(0))))continue;
    float facing=dot(n,l);
    front+=irradiance*max(facing,0);back+=irradiance*max(-facing,0);
    // A clamped-cosine light's two-band fit: a quarter of it everywhere, half along l.
    c0+=.25*irradiance;c1r+=l*(.5*irradiance.r);c1g+=l*(.5*irradiance.g);c1b+=l*(.5*irradiance.b);
  }
  const float invPi=.3183098861837907;
  vec3 flatLight=front+translucency*back;
  // The sphere: the two bands as one light along their luminance-weighted gradient (exact for a
  // single light) plus what remains of the constant band as ambient light.
  vec3 gradient=.2126*c1r+.7152*c1g+.0722*c1b;
  vec3 axis=length(gradient)>0?normalize(gradient):v;
  vec3 strength=2*max(vec3(dot(c1r,axis),dot(c1g,axis),dot(c1b,axis)),vec3(0));
  vec3 ambient=max(c0-.25*strength,vec3(0))+translucency*back;
  vec3 lit=color*invPi*mix(flatLight,ambient,roundness);
  lobe=color*invPi*strength*(roundness*response);
  vec3 right=lightingWord3(block+31u),down=lightingWord3(block+34u);
  vec3 x=right-v*dot(v,right);x=length(x)>0?normalize(x):vec3(1,0,0);
  vec3 y=down-v*dot(v,down)-x*dot(x,down);y=length(y)>0?normalize(y):vec3(0,1,0);
  direction=vec3(dot(axis,x),dot(axis,y),dot(axis,v));
  return mix(color,lit,response);
}
// Octahedral 8+8-bit packing of a unit vector (the lit record's lobe direction).
uint packOctahedral(vec3 d){
  vec2 q=d.xy/max(abs(d.x)+abs(d.y)+abs(d.z),1e-20);
  if(d.z<0)q=(1-abs(q.yx))*vec2(q.x>=0?1:-1,q.y>=0?1:-1);
  uvec2 bits=uvec2(clamp(round((q*.5+.5)*255),0,255));
  return bits.x|(bits.y<<8u);
}
vec3 unpackOctahedral(uint bits){
  vec2 q=vec2(bits&255u,(bits>>8u)&255u)/255*2-1;
  vec3 d=vec3(q,1-abs(q.x)-abs(q.y));
  if(d.z<0)d.xy=(1-abs(d.yx))*vec2(d.x>=0?1:-1,d.y>=0?1:-1);
  return normalize(d);
}
