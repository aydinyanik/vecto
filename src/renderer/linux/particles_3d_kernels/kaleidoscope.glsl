// Kaleidoscope copies (particles-3d.md 8.10; table layout in particles_3d_kaleidoscope.hpp).
// Every particle slot is drawn kaleidoCopies() times: a handle names copy c of slot s as
// c * capacity + s, so without copies a handle is the slot itself. A copy draws its source
// through the projection rows composed with the copy's matrix, so positions, Card and Sprite
// axes, Streaks, Trails and lines all follow the reflection or turn; lighting stays the
// source's. Source points outside the copy's planes are not drawn by it.
// The includer declares `table`, row() and the push block `p` (ids.x: particle capacity,
// ids.w: the table window).
const uint kKaleidoPlanes=16u,kKaleidoSpaceWords=16u+4u*kKaleidoPlanes;
// Copy entries: ~0u draws the plain particle, 0 draws nothing (a population with fewer copies).
const uint kKaleidoPlain=0xffffffffu;
uint kaleidoSection(){return table[table[table[p.ids.w]+40u+2069u]+3u];}
uint kaleidoCopies(){uint s=kaleidoSection();return s==0u?1u:table[s];}
// Some copy is cut by planes: projection records end with kKaleidoClipWords clip words.
bool kaleidoClips(){uint s=kaleidoSection();return s!=0u && table[s+1u]!=0u;}
uint handleSlot(uint handle){return handle%p.ids.x;}
uint handleCopy(uint handle){return handle/p.ids.x;}
// The words of `copy` of `population` for a particle in local (true) or world space.
uint kaleidoSpace(uint population,uint copy,bool local){
  uint s=kaleidoSection();
  if(s==0u)return copy==0u?kKaleidoPlain:0u;
  uint groups=table[s+3u],chain=population<groups?table[s+4u+population]:0xffffffffu;
  if(chain==0xffffffffu)return copy==0u?kKaleidoPlain:0u;
  uint at=s+4u+groups+2u*chain;
  if(copy>=table[at+1u])return 0u;
  return table[at]+copy*2u*kKaleidoSpaceWords+(local?kKaleidoSpaceWords:0u);
}
// The copy words of `handle`, read from its slot's flags (population and space).
uint kaleidoHandleSpace(uint handle,uint flags){
  return kaleidoSpace((flags>>2u)&0x1fffffu,handleCopy(handle),(flags&1u)!=0u);
}
// Projection rows of the copy: rows'(x) = rows(M x).
vec4 kaleidoRow(uint space,vec4 r){
  if(space==kKaleidoPlain || space==0u)return r;
  return r.x*row(space)+r.y*row(space+4u)+r.z*row(space+8u)+vec4(0,0,0,r.w);
}
void kaleidoRows(uint space,inout vec4 rows[4]){for(uint k=0u;k<4u;++k)rows[k]=kaleidoRow(space,rows[k]);}
// The copy is a reflection: camera-facing Sprites, upright by construction, flip horizontally.
bool kaleidoFlipped(uint space){return space!=kKaleidoPlain && space!=0u && table[space+13u]!=0u;}
uint kaleidoPlaneCount(uint space){return space==kKaleidoPlain || space==0u?0u:table[space+12u];}
vec4 kaleidoPlane(uint space,uint k){return row(space+16u+4u*k);}
// Clips the segment a-b (xyz, w carried along) to the source region of the copy; false when
// none of it remains. cutA/cutB: an end was moved onto a plane.
bool kaleidoClip(uint space,inout vec4 a,inout vec4 b,out bool cutA,out bool cutB){
  cutA=false;cutB=false;
  float t0=0,t1=1;
  for(uint k=0u;k<kaleidoPlaneCount(space);++k){
    vec4 plane=kaleidoPlane(space,k);
    float da=dot(plane.xyz,a.xyz)+plane.w,db=dot(plane.xyz,b.xyz)+plane.w;
    if(da<0 && db<0)return false;
    if(da<0){float t=da/(da-db);if(t>t0){t0=t;cutA=true;}}
    else if(db<0){float t=da/(da-db);if(t<t1){t1=t;cutB=true;}}
  }
  if(!(t1>t0))return false;
  vec4 start=a,end=b;
  a=mix(start,end,t0);b=mix(start,end,t1);
  return true;
}
