// The 3D Layer's light as lit particles (tiles.comp, particles-3d.md 8.6) and relit Gaussian
// Splats (splat.glsl, gaussian-splats.md 6) read it; written by particles_3d_lighting.cpp.
// Needs `table`. Positions and normals are in origin-relative layer space.
//
// Area light record (20 words at `base`): centre, emission axis, unit u, unit v, half width,
// half height, flux rgb (W), cos half spread (0 for 180 degrees), sin^2 half spread, area (m^2).
// Environment record (30 words at `base`): on (uint), cos and sin of its rotation about the
// page's up axis, then nine irradiance coefficients (RGB, gain applied) in the path tracer's
// unrotated environment frame.
float lightingWord(uint o){return uintBitsToFloat(table[o]);}
vec3 lightingWord3(uint o){return vec3(lightingWord(o),lightingWord(o+1u),lightingWord(o+2u));}
// The share of a unit disc centred at 0 lying at x <= s.
float discShareBelow(float s){
  s=clamp(s,-1.,1.);
  return 1-(acos(s)-s*sqrt(1-s*s))*.3183098861837907;
}
// The irradiance (W/m^2) at layer point `at` of a surface facing the light, and the unit
// direction `l` toward it: the Area Light as the path tracer radiates it (radiance power / (pi
// area sin^2 half spread) inside the cone), seen from the panel's nearest point, so a collimated
// light keeps its rectangle and a wide one falls off with the square of the distance. As in the
// path tracer, every panel point radiates into its own cone, so the cone's edge is soft across
// the panel: `at` takes the share of its cone footprint (the panel points less than height * tan(
// half spread) from its foot on the panel) that the panel covers. A surface with normal n receives
// irradiance * max(dot(n, l), 0). `metres` is metres per layer unit.
vec3 areaLight(uint base,float metres,vec3 at,out vec3 l){
  l=vec3(0,0,1);
  vec3 q=at-lightingWord3(base);
  vec3 axis=lightingWord3(base+3u),u=lightingWord3(base+6u),v=lightingWord3(base+9u);
  vec2 extent=vec2(lightingWord(base+12u),lightingWord(base+13u));
  vec2 foot=vec2(dot(q,u),dot(q,v));
  vec2 uv=clamp(foot,-extent,extent);
  vec3 d=q-u*uv.x-v*uv.y;
  float distance=length(d);
  if(!(distance>0))return vec3(0);
  vec3 toward=d/distance;
  l=-toward;
  float facing=dot(axis,toward);
  if(facing<=0)return vec3(0);
  // Spread below 180 degrees: per panel axis, the share of the footprint disc inside the panel's
  // band, as a share of its largest (the smaller of disc and panel fully overlapping). A
  // collimated light (zero radius) keeps its hard rectangle.
  float cone=lightingWord(base+17u),profile=1;
  if(cone>0){
    float height=dot(q,axis);
    if(!(height>0))return vec3(0);
    float radius=height*sqrt(lightingWord(base+18u))/cone;
    vec2 share=vec2(lessThanEqual(abs(foot),extent));
    if(radius>0){
      for(int k=0;k<2;++k){
        float inside=discShareBelow((extent[k]-foot[k])/radius)-discShareBelow((-extent[k]-foot[k])/radius);
        float largest=discShareBelow(extent[k]/radius)-discShareBelow(-extent[k]/radius);
        share[k]=largest>0?clamp(inside/largest,0.,1.):0.;
      }
    }
    profile=share.x*share.y;
    if(!(profile>0))return vec3(0);
  }
  float far=distance*metres;
  float spread=3.141592653589793*lightingWord(base+18u)*far*far+lightingWord(base+19u);
  return lightingWord3(base+14u)*(facing*profile/max(spread,1e-12));
}
// Irradiance on a layer-space unit normal `n` from the environment record at `base` (zero when
// off): layer +y points down the page, the path tracer's world up is -y (ray_camera_view.cpp
// world_from_artboard), and its rotation turns the environment about that axis.
vec3 environmentIrradiance(uint base,vec3 n){
  if(table[base]==0u)return vec3(0);
  float c=lightingWord(base+1u),s=lightingWord(base+2u);
  vec3 w=vec3(n.x,-n.y,-n.z);
  vec3 d=vec3(c*w.x-s*w.z,w.y,s*w.x+c*w.z);
  float basis[9]=float[9](.282095,.488603*d.y,.488603*d.z,.488603*d.x,1.092548*d.x*d.y,1.092548*d.y*d.z,
      .315392*(3*d.z*d.z-1),1.092548*d.x*d.z,.546274*(d.x*d.x-d.y*d.y));
  vec3 e=vec3(0);
  for(uint i=0u;i<9u;++i)e+=lightingWord3(base+3u+3u*i)*basis[i];
  return max(e,vec3(0));
}
