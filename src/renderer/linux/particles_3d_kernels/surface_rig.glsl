// Posable distance grids (particles-3d.md 7.4): a deforming glTF model whose grid the GPU bakes
// at every step start (surfacebake.comp), in the layout of particles_3d_surface_rig.hpp. Header
// word 14 of a grid is the offset of its rig section, zero for a grid baked on the CPU. The
// including kernel binds the grid pool as `surfaces` (binding 13).
const uint kSurfaceRigNone=0xffffffffu;
uint surfaceRig(uint g) {return surfaces[g+14u];}
// Field `field` of the rig section: 0 vertex count, 1 triangle count, 2 palette count, 3 morph
// weight count, 4-11 the offsets of the parts, vertices, triangles, palette boxes, posed
// vertices, the final and the spare nearest-triangle buffers and the crossings.
uint surfaceRigField(uint g,uint field) {return surfaces[g+surfaceRig(g)+field];}
// Vertex `v` posed at the step start (which 0) or end (which 1), in the object's frame.
vec3 surfaceRigPosed(uint g,uint v,uint which) {
  uint at=g+surfaceRigField(g,8u)+6u*v+3u*which;
  return vec3(uintBitsToFloat(surfaces[at]),uintBitsToFloat(surfaces[at+1u]),uintBitsToFloat(surfaces[at+2u]));
}
uvec3 surfaceRigTriangle(uint g,uint t) {
  uint at=g+surfaceRigField(g,6u)+4u*t;
  return uvec3(surfaces[at],surfaces[at+1u],surfaces[at+2u]);
}
// The barycentric weights of the point of triangle a-b-c nearest `q` (degenerate triangles
// included).
vec3 surfaceRigBarycentric(vec3 q,vec3 a,vec3 b,vec3 c) {
  vec3 ab=b-a,ac=c-a,aq=q-a;
  float d1=dot(ab,aq),d2=dot(ac,aq);
  if(d1<=0. && d2<=0.)return vec3(1,0,0);
  vec3 bq=q-b;
  float d3=dot(ab,bq),d4=dot(ac,bq);
  if(d3>=0. && d4<=d3)return vec3(0,1,0);
  float vc=d1*d4-d3*d2;
  if(vc<=0. && d1>=0. && d3<=0.) {
    float v=d1/(d1-d3);
    return vec3(1.-v,v,0);
  }
  vec3 cq=q-c;
  float d5=dot(ab,cq),d6=dot(ac,cq);
  if(d6>=0. && d5<=d6)return vec3(0,0,1);
  float vb=d5*d2-d1*d6;
  if(vb<=0. && d2>=0. && d6<=0.) {
    float w=d2/(d2-d6);
    return vec3(1.-w,0,w);
  }
  float va=d3*d6-d5*d4;
  if(va<=0. && d4-d3>=0. && d5-d6>=0.) {
    float w=(d4-d3)/((d4-d3)+(d5-d6));
    return vec3(0,1.-w,w);
  }
  float total=va+vb+vc;
  if(!(total>0.))return vec3(1,0,0);
  float v=vb/total,w=vc/total;
  return vec3(1.-v-w,v,w);
}
// How the surface point nearest the object-frame point `q` moves over the step: the point of
// the nearest triangle of the lattice point closest to `q`, posed at the step start, carried by
// the same weights to the step end. Zero for a grid baked on the CPU.
vec3 surfaceRigCarry(uint g,vec3 q) {
  if(surfaceRig(g)==0u)return vec3(0);
  uvec3 size=uvec3(surfaces[g],surfaces[g+1u],surfaces[g+2u]);
  float cell=uintBitsToFloat(surfaces[g+3u]);
  vec3 first=vec3(uintBitsToFloat(surfaces[g+4u]),uintBitsToFloat(surfaces[g+5u]),uintBitsToFloat(surfaces[g+6u]));
  if(any(equal(size,uvec3(0))) || !(cell>0.))return vec3(0);
  uvec3 at=uvec3(clamp(round((q-first)/cell),vec3(0),vec3(size-1u)));
  uint t=surfaces[g+surfaceRigField(g,9u)+at.x+size.x*(at.y+size.y*at.z)];
  if(t==kSurfaceRigNone)return vec3(0);
  uvec3 v=surfaceRigTriangle(g,t);
  vec3 a=surfaceRigPosed(g,v.x,0u),b=surfaceRigPosed(g,v.y,0u),c=surfaceRigPosed(g,v.z,0u);
  vec3 w=surfaceRigBarycentric(q,a,b,c);
  vec3 start=w.x*a+w.y*b+w.z*c;
  vec3 end=w.x*surfaceRigPosed(g,v.x,1u)+w.y*surfaceRigPosed(g,v.y,1u)+w.z*surfaceRigPosed(g,v.z,1u);
  return end-start;
}
