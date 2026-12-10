// Objects an Avoid operator avoids (particles-3d.md 7.4). After an Avoid record's population
// flags come the object count, the Margin (artboard units) and kAvoidSurfaceWords words per
// object: the first word of its distance grid in the grid pool, the length of one object
// unit in artboard units, and three poses of four words a row: start-from-world,
// end-from-world and world-from-start.
// The including kernel binds the grid pool as `surfaces` (binding 13): the grids stay on the
// GPU between submissions. A distance grid (Particle3DSurfaceGrid) is in the object's own frame: 16 header words (the
// points along x, y and z; the spacing between points; the first point's xyz; 1 when the
// surface is closed; the low and high corner of the surface's bounds; two spare words), then
// one distance per point, x fastest: the distance to the nearest surface point, negative
// inside a closed surface.
const uint kAvoidSurfaceWords=38u;
float avoidWord(uint o) {return uintBitsToFloat(table[o]);}
uint avoidSurfaceBase(uint o) {return o+12u+table[o+11u];}
uint avoidSurfaces(uint o) {return table[avoidSurfaceBase(o)];}
vec3 avoidPose(uint at,vec3 v,float w) {
  vec4 q=vec4(v,w);
  return vec3(dot(vec4(avoidWord(at),avoidWord(at+1u),avoidWord(at+2u),avoidWord(at+3u)),q),
      dot(vec4(avoidWord(at+4u),avoidWord(at+5u),avoidWord(at+6u),avoidWord(at+7u)),q),
      dot(vec4(avoidWord(at+8u),avoidWord(at+9u),avoidWord(at+10u),avoidWord(at+11u)),q));
}
vec3 avoidWords3(uint at) {return vec3(avoidWord(at),avoidWord(at+1u),avoidWord(at+2u));}
float avoidGridWord(uint at) {return uintBitsToFloat(surfaces[at]);}
vec3 avoidGridWords3(uint at) {return vec3(avoidGridWord(at),avoidGridWord(at+1u),avoidGridWord(at+2u));}
float avoidGridPoint(uint g,uvec3 size,uvec3 at) {return avoidGridWord(g+16u+at.x+size.x*(at.y+size.y*at.z));}
// The grid's distance at the object-frame point `q`: between the eight points around it;
// outside the grid, the distance at the nearest grid point plus the way to that point.
// `within` tells whether `q` lies in the grid.
float avoidSurfaceDistance(uint g,vec3 q,out bool within) {
  uvec3 size=uvec3(surfaces[g],surfaces[g+1u],surfaces[g+2u]);
  float cell=avoidGridWord(g+3u);
  vec3 low=avoidGridWords3(g+4u);
  vec3 held=clamp(q,low,low+cell*vec3(size-1u));
  vec3 cells=(held-low)/cell;
  uvec3 base=min(uvec3(cells),size-2u);
  vec3 share=cells-vec3(base);
  float near=mix(
      mix(avoidGridPoint(g,size,base),avoidGridPoint(g,size,base+uvec3(1u,0u,0u)),share.x),
      mix(avoidGridPoint(g,size,base+uvec3(0u,1u,0u)),avoidGridPoint(g,size,base+uvec3(1u,1u,0u)),share.x),share.y);
  float far=mix(
      mix(avoidGridPoint(g,size,base+uvec3(0u,0u,1u)),avoidGridPoint(g,size,base+uvec3(1u,0u,1u)),share.x),
      mix(avoidGridPoint(g,size,base+uvec3(0u,1u,1u)),avoidGridPoint(g,size,base+uvec3(1u,1u,1u)),share.x),share.y);
  float away=length(q-held);
  within=away==0.;
  return mix(near,far,share.z)+away;
}
// Whether a look-ahead of `reach` artboard units from `point` along the unit `direction`
// closes in on an object of the Avoid record `o` to within its Margin. `travel` is how far the
// particle moves in this step: the look-ahead is taken in each object's frame as the object
// moves over the step, so an object that comes towards the particle is seen. A place counts
// only when it is nearer to the surface than the particle is now, so a particle that runs
// along a surface, or leaves a margin it is already in, goes free. With `nearest`, `share` is
// how far along the look-ahead the first such place lies and `normal` the direction away from
// the surface there, in artboard space (zero where the grid is flat); otherwise the first
// find ends the search.
bool avoidSurfaceHit(uint o,float reach,float travel,vec3 point,vec3 direction,bool nearest,out float share,out vec3 normal) {
  share=2.;
  normal=vec3(0);
  uint base=avoidSurfaceBase(o),count=table[base],hitRecord=0u;
  float margin=avoidWord(base+1u);
  vec3 hitPoint=vec3(0);
  for(uint k=0u;k<count;++k) {
    uint r=base+2u+k*kAvoidSurfaceWords,g=table[r];
    float cell=avoidGridWord(g+3u);
    vec3 from=avoidPose(r+2u,point,1.),span;
    if(travel>0.)span=(avoidPose(r+14u,point+direction*travel,1.)-from)*(reach/travel);
    else span=avoidPose(r+2u,direction,0.)*reach;
    float size=length(span);
    if(!(size>0.))continue;
    // An open surface has no inside, so it keeps the gap its grid can still tell from zero.
    float limit=max(margin/avoidWord(r+1u),surfaces[g+7u]!=0u?0.:.6*cell);
    vec3 low=avoidGridWords3(g+8u),high=avoidGridWords3(g+11u);
    // Too far from the surface's bounds to reach the margin.
    if(length(max(max(low-from,from-high),vec3(0)))-limit>size)continue;
    bool within;
    float first=avoidSurfaceDistance(g,from,within),d=first,t=0.;
    for(uint n=0u;n<48u;++n) {
      vec3 q=from+span*t;
      if(n!=0u)d=avoidSurfaceDistance(g,q,within);
      if(d<=limit && d<first-1e-3*cell) {
        if(!nearest)return true;
        if(t<share) {
          share=t;
          hitRecord=r;
          hitPoint=q;
        }
        break;
      }
      if(t>=1.)break;
      // Outside the grid the surface is at least as far as its bounds.
      float clear=within?d:length(max(max(low-q,q-high),vec3(0)));
      t=min(t+max(clear-limit,.5*cell)/size,1.);
    }
  }
  if(hitRecord==0u)return false;
  // The grid's slope there points away from the surface; the inverse pose's rows carry it to
  // artboard space.
  uint g=table[hitRecord];
  float cell=avoidGridWord(g+3u);
  bool unused;
  vec3 slope=vec3(
      avoidSurfaceDistance(g,hitPoint+vec3(cell,0,0),unused)-avoidSurfaceDistance(g,hitPoint-vec3(cell,0,0),unused),
      avoidSurfaceDistance(g,hitPoint+vec3(0,cell,0),unused)-avoidSurfaceDistance(g,hitPoint-vec3(0,cell,0),unused),
      avoidSurfaceDistance(g,hitPoint+vec3(0,0,cell),unused)-avoidSurfaceDistance(g,hitPoint-vec3(0,0,cell),unused));
  vec3 away=avoidWords3(hitRecord+2u)*slope.x+avoidWords3(hitRecord+6u)*slope.y+avoidWords3(hitRecord+10u)*slope.z;
  float size=length(away);
  if(size>0.)normal=away/size;
  return true;
}
