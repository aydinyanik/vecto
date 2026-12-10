// Solids for 3D particles (particles-3d.md 8.6, P3D-006 C): the 3D Layer's solids and glTF meshes
// as triangles rasterized by compute, shared by the solid shadow layer (solid_shadow.comp) and a
// traced region's surface depth (solid_depth.comp). One workgroup of 64 per triangle hands each
// covered cell's depth to the includer's solidWrite(), which keeps the nearest.
// The includer declares buffers `geometry` (binding 1) and `instances` (binding 2) and the
// push constants `p` (ids.x triangles, ids.z instances), and defines solidWrite() after this.
// Instances are 16 words:
//   0-11  grid_from_local rows (3 x 4)   12 first vertex word   13 first triangle word
//   14    the instance's first triangle in the dispatch
//   15    its triangle count; bit 31: a mesh with Receive Shadows off
// Geometry holds the meshes' vertices (3 floats each) and their triangles (3 vertex indices
// each, relative to the mesh's first vertex).
const uint kInstanceWords=16u;
const uint kReceiveOff=0x80000000u;

// Writes `depth` into cell `cell`; `excluded`: the triangle's mesh has Receive Shadows off.
void solidWrite(ivec2 cell,float depth,bool excluded);

float instanceWord(uint at){return uintBitsToFloat(instances[at]);}
vec3 solidVertex(uint word){
  return vec3(uintBitsToFloat(geometry[word]),uintBitsToFloat(geometry[word+1u]),uintBitsToFloat(geometry[word+2u]));
}
// The instance holding dispatch triangle `triangle` (the last whose first is not after it).
uint solidInstance(uint triangle){
  uint low=0u,high=p.ids.z;
  while(high-low>1u){
    uint middle=(low+high)/2u;
    if(instances[middle*kInstanceWords+14u]<=triangle)low=middle;else high=middle;
  }
  return low;
}
// This workgroup's triangle in grid space; false past the last one.
bool solidTriangle(out vec3 points[3],out bool excluded){
  uint triangle=gl_WorkGroupID.x+gl_WorkGroupID.y*65535u;
  if(triangle>=p.ids.x)return false;
  uint instance=solidInstance(triangle),at=instance*kInstanceWords;
  uint local=triangle-instances[at+14u];
  if(local>=(instances[at+15u]&~kReceiveOff))return false;
  excluded=(instances[at+15u]&kReceiveOff)!=0u;
  uint indices=instances[at+13u]+3u*local,first=instances[at+12u];
  for(uint k=0u;k<3u;++k){
    vec4 point=vec4(solidVertex(first+3u*geometry[indices+k]),1);
    points[k]=vec3(dot(vec4(instanceWord(at),instanceWord(at+1u),instanceWord(at+2u),instanceWord(at+3u)),point),
                   dot(vec4(instanceWord(at+4u),instanceWord(at+5u),instanceWord(at+6u),instanceWord(at+7u)),point),
                   dot(vec4(instanceWord(at+8u),instanceWord(at+9u),instanceWord(at+10u),instanceWord(at+11u)),point));
  }
  return true;
}
// Clips view-space triangle `q` (z the depth) in front of `near` unless orthographic: at most
// four corners.
uint solidClip(vec3 q[3],float near,bool orthographic,out vec3 polygon[4]){
  uint corners=0u;
  for(uint k=0u;k<3u;++k){
    vec3 s=q[k],e=q[(k+1u)%3u];
    bool sIn=orthographic || s.z>=near,eIn=orthographic || e.z>=near;
    if(sIn)polygon[corners++]=s;
    if(sIn!=eIn)polygon[corners++]=mix(s,e,(near-s.z)/(e.z-s.z));
  }
  return corners;
}
// One projected triangle: cell positions `a`, `b`, `c` with their interpolated value (the inverse
// depth in perspective, the depth when orthographic), into the cells of a `size` grid whose
// centres it covers.
void solidRasterize(vec3 a,vec3 b,vec3 c,bool orthographic,ivec2 size,bool excluded){
  float area=(b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);
  if(!(abs(area)>1e-12))return;
  ivec2 low=max(ivec2(floor(min(a.xy,min(b.xy,c.xy))-.5)),ivec2(0));
  ivec2 high=min(ivec2(ceil(max(a.xy,max(b.xy,c.xy))-.5)),size-1);
  if(any(greaterThan(low,high)))return;
  uint width=uint(high.x-low.x+1),count=width*uint(high.y-low.y+1);
  for(uint k=gl_LocalInvocationID.x;k<count;k+=64u){
    ivec2 cell=low+ivec2(int(k%width),int(k/width));
    vec2 centre=vec2(cell)+.5;
    float wa=((b.x-centre.x)*(c.y-centre.y)-(b.y-centre.y)*(c.x-centre.x))/area;
    float wb=((c.x-centre.x)*(a.y-centre.y)-(c.y-centre.y)*(a.x-centre.x))/area;
    float wc=1-wa-wb;
    if(wa<0 || wb<0 || wc<0)continue;
    float value=wa*a.z+wb*b.z+wc*c.z;
    // An orthographic depth may be negative (the implicit front view puts the artboard at 0).
    float depth=orthographic?value:1/max(value,1e-30);
    if(isinf(depth) || isnan(depth) || (!orthographic && !(depth>0)))continue;
    solidWrite(cell,depth,excluded);
  }
}
