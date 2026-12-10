#pragma once
namespace vecto::solid {
// Texture coordinates and vertex colors of a diced mesh come from its base surface (diced_mesh.hpp).
SOLID_DEVICE inline glm::vec2 source_uv(const MeshView& shown,Hit at,unsigned set) {
  const auto surface=surface_hit(shown,at);
  const auto& mesh=*surface.mesh;
  const auto hit=surface.hit;
  if(!mesh.surface)return glm::vec2(0);
  const auto t=mesh.triangles[hit.triangle];const auto& a=mesh.surface[t.a];const auto& b=mesh.surface[t.b];const auto& c=mesh.surface[t.c];
  return (1-hit.u-hit.v)*glm::vec2(a.uv[set][0],a.uv[set][1])+hit.u*glm::vec2(b.uv[set][0],b.uv[set][1])+hit.v*glm::vec2(c.uv[set][0],c.uv[set][1]);
}
SOLID_DEVICE inline glm::vec4 source_color(const MeshView& shown,Hit at) {
  const auto surface=surface_hit(shown,at);
  const auto& mesh=*surface.mesh;
  const auto hit=surface.hit;
  if(!mesh.surface)return glm::vec4(1);
  const auto t=mesh.triangles[hit.triangle];const auto& a=mesh.surface[t.a];const auto& b=mesh.surface[t.b];const auto& c=mesh.surface[t.c];
  return (1-hit.u-hit.v)*glm::vec4(a.color[0],a.color[1],a.color[2],a.color[3])+
      hit.u*glm::vec4(b.color[0],b.color[1],b.color[2],b.color[3])+hit.v*glm::vec4(c.color[0],c.color[1],c.color[2],c.color[3]);
}
SOLID_DEVICE inline int source_wrap(int p,int size,int mode) {
  if(mode==33071)return glm::clamp(p,0,size-1);
  const int period=mode==33648 ? 2*size : size;
  p=((p%period)+period)%period;
  return p>=size ? period-1-p : p;
}
SOLID_DEVICE inline glm::vec4 source_texel(TextureView t,int x,int y,const SurfaceMap& map) {
  const auto index=unsigned(source_wrap(y,int(t.height),map.wrap_t))*t.width+unsigned(source_wrap(x,int(t.width),map.wrap_s));
  if(t.source_pixels) {const auto p=t.source_pixels[index];return {half_float(p.r),half_float(p.g),half_float(p.b),half_float(p.a)};}
  const auto p=t.pixels[index];return {p.r,p.g,p.b,p.a};
}
SOLID_DEVICE inline float source_coordinate(float coordinate, int mode) {
  if (mode == 33071) return glm::clamp(coordinate, 0.f, 1.f);
  const float period = mode == 33648 ? 2.f : 1.f;
  return coordinate - period * glm::trunc(coordinate / period);
}
SOLID_DEVICE inline glm::vec4 source_level(TextureView t, glm::vec2 uv,
    const SurfaceMap& map, bool linear) {
  if (!core::lens_finite(uv.x) || !core::lens_finite(uv.y)) return glm::vec4(0);
  uv = {source_coordinate(uv.x, map.wrap_s), source_coordinate(uv.y, map.wrap_t)};
  const auto p = uv * glm::vec2(t.width, t.height);
  if (!linear) return source_texel(t, int(glm::floor(p.x)), int(glm::floor(p.y)), map);
  const auto q = p - .5f;
  const int x = int(glm::floor(q.x)), y = int(glm::floor(q.y));
  return glm::mix(
      glm::mix(source_texel(t, x, y, map), source_texel(t, x + 1, y, map), q.x - float(x)),
      glm::mix(source_texel(t, x, y + 1, map), source_texel(t, x + 1, y + 1, map), q.x - float(x)),
      q.y - float(y));
}
// Primary samples use their raw film pixel even with a finite aperture. Other
// paths project the posed barycentric world point through the current viewing camera.
SOLID_DEVICE inline glm::vec3 source_field_values(const TransportScene& scene,Hit hit,const SurfaceMap& map,bool scale=false) {
  const auto texture=scale?map.field_scale_texture:map.field_texture;
  if(texture==~0u)return glm::vec3(0);
  glm::vec2 artboard(hit.artboard_x,hit.artboard_y);
  if(!hit.primary_sample) {
    if(!scene.camera)return glm::vec3(0);
    const auto& instance=scene.instances[hit.instance];const auto mesh=scene.meshes[instance.mesh];
    const auto t=mesh.triangles[hit.triangle];
    const auto local=(1-hit.u-hit.v)*v(mesh.vertices[t.a])+hit.u*v(mesh.vertices[t.b])+hit.v*v(mesh.vertices[t.c]);
    const auto* m=instance.world_from_local.values;
    const glm::vec3 world(m[0]*local.x+m[1]*local.y+m[2]*local.z+m[3],
        m[4]*local.x+m[5]*local.y+m[6]*local.z+m[7],m[8]*local.x+m[9]*local.y+m[10]*local.z+m[11]);
    const auto& camera=*scene.camera;const auto* c=camera.world_from_view;
    const glm::vec3 x(c[0],c[4],c[8]),y(c[1],c[5],c[9]),z(c[2],c[6],c[10]);
    const auto delta=world-glm::vec3(c[3],c[7],c[11]);
    const float determinant=glm::dot(x,glm::cross(y,z));
    if(glm::abs(determinant)<1e-20f)return glm::vec3(0);
    const glm::vec3 view(glm::dot(delta,glm::cross(y,z))/determinant,
        glm::dot(delta,glm::cross(z,x))/determinant,glm::dot(delta,glm::cross(x,y))/determinant);
    if(!camera.orthographic && !(view.z>0))return glm::vec3(0);
    const float divisor=camera.orthographic ? 1.f : view.z;
    artboard={camera.fx*view.x/divisor+camera.cx,camera.fy*view.y/divisor+camera.cy};
    if(camera.lens_model!=~0u) {
      const auto* k=camera.lens_terms;const float f=camera.lens_focal;
      const float ix=(artboard.x-camera.lens_centre[0])/f,iy=(artboard.y-camera.lens_centre[1])/f;
      if(glm::length(glm::vec2(ix,iy))>camera.lens_ideal_limit)return glm::vec3(0);
      float rx{},ry{},j[4]{};
      core::lens_distort_jacobian(static_cast<core::LensModelKind>(camera.lens_model),k[0],k[1],k[2],k[3],k[4],ix,iy,rx,ry,j);
      if(!(j[0]*j[3]-j[1]*j[2]>0))return glm::vec3(0);
      artboard={camera.lens_centre[0]+f*rx,camera.lens_centre[1]+f*ry};
    }
  }
  const auto* p=map.field_from_artboard;
  const glm::vec2 uv(p[0]*artboard.x+p[1]*artboard.y+p[2],p[3]*artboard.x+p[4]*artboard.y+p[5]);
  // Invalid/behind-camera and out-of-domain secondary hits have neutral modulation.
  if(!(uv.x>=0 && uv.x<=1 && uv.y>=0 && uv.y<=1))return glm::vec3(0);
  SurfaceMap sampling;sampling.wrap_s=33071;sampling.wrap_t=33071;
  const auto value=source_level(scene.textures[texture],uv,sampling,true);
  if(scale)return {map.field_scale_minimum[0]+map.field_scale_extent[0]*value.r,map.field_scale_minimum[1]+map.field_scale_extent[1]*value.g,0};
  return {map.field_minimum+map.field_extent*value.r,map.field_minimum_v+map.field_extent_v*value.g,map.field_minimum_rotation+map.field_extent_rotation*value.b};
}
SOLID_DEVICE inline glm::vec2 source_field_uv(const TransportScene& scene,Hit hit,const SurfaceMap& map) {
  return glm::vec2(source_field_values(scene,hit,map));
}
SOLID_DEVICE inline SurfaceMap source_local_mapping(const TransportScene& scene,Hit hit,const SurfaceMap& map) {
  if(map.field_texture==~0u)return map;
  auto result=map;const auto field=source_field_values(scene,hit,map);
  const auto delta=source_field_values(scene,hit,map,true);
  const glm::vec2 scale=glm::vec2(map.tag_scale[0],map.tag_scale[1])*(glm::vec2(1)+glm::vec2(delta));
  const float angle=(map.tag_rotation+field.z)*0.017453292519943295f,c=glm::cos(angle),s=glm::sin(angle);
  const float x=c*scale.x,y=-s*scale.y,z=s*scale.x,w=c*scale.y;
  const auto& a=map.material_transform;auto& m=result.transform;
  m[0]=x*a[0]+y*a[3];m[1]=x*a[1]+y*a[4];m[2]=x*a[2]+y*a[5]+map.tag_offset[0]+field.x;
  m[3]=z*a[0]+w*a[3];m[4]=z*a[1]+w*a[4];m[5]=z*a[2]+w*a[5]+map.tag_offset[1]+field.y;
  // P5 polar-factor transpose, including reflections and the singular fallback.
  // Factor the determinant: composing rank-one floats can introduce a false nonzero determinant.
  const float det=scale.x*scale.y*(a[0]*a[4]-a[1]*a[3]),sign=det<0?-1.f:1.f;
  const float u=m[0]+sign*m[4],v=m[3]-sign*m[1],length=glm::length(glm::vec2(u,v));
  const float magnitude=glm::max(glm::max(glm::abs(m[0]),glm::abs(m[1])),glm::max(glm::abs(m[3]),glm::abs(m[4])));
  auto& n=result.normal_orientation;
  if(glm::abs(det)<=1e-12f*magnitude*magnitude || length==0) {n[0]=0;n[1]=0;n[2]=0;n[3]=0;}
  else {n[0]=u/length;n[1]=v/length;n[2]=-sign*v/length;n[3]=sign*u/length;}
  return result;
}
SOLID_DEVICE inline glm::vec4 source_sample_level(TextureView texture,glm::vec2 uv,const SurfaceMap& map,float lod);
SOLID_DEVICE inline glm::vec4 source_sample(const TransportScene& scene,Hit hit,const SurfaceMap& map,float footprint=0) {
  if(map.texture==~0u)return glm::vec4(1);
  const auto& instance=scene.instances[hit.instance];const auto mesh=scene.meshes[instance.mesh];
  const auto local=source_local_mapping(scene,hit,map);
  const auto original=source_uv(mesh,hit,map.uv);const auto& m=local.transform;
  glm::vec2 uv(m[0]*original.x+m[1]*original.y+m[2],m[3]*original.x+m[4]*original.y+m[5]);
  auto texture=scene.textures[map.texture];float lod=0;
  // A diced mesh's texel density is its base triangle's: textures stay on the base surface.
  const auto base=surface_hit(mesh,hit);
  const auto& surface_mesh=*base.mesh;
  if(footprint>0 && surface_mesh.surface) {
    const auto t=surface_mesh.triangles[base.hit.triangle];const auto& world=instance.world_from_local.values;
    float density=0;
    const unsigned indices[3]{t.a,t.b,t.c};
    for(unsigned i=0;i<3;++i) {
      const auto a=indices[i],b=indices[(i+1)%3];const auto edge=v(surface_mesh.vertices[b])-v(surface_mesh.vertices[a]);
      const glm::vec3 e(world[0]*edge.x+world[1]*edge.y+world[2]*edge.z,world[4]*edge.x+world[5]*edge.y+world[6]*edge.z,world[8]*edge.x+world[9]*edge.y+world[10]*edge.z);
      const auto& av=surface_mesh.surface[a];const auto& bv=surface_mesh.surface[b];
      const glm::vec2 d(bv.uv[map.uv][0]-av.uv[map.uv][0],bv.uv[map.uv][1]-av.uv[map.uv][1]);
      density=glm::max(density,glm::length(glm::vec2((m[0]*d.x+m[1]*d.y)*float(texture.width),(m[3]*d.x+m[4]*d.y)*float(texture.height)))/glm::max(glm::length(e),1e-12f));
    } lod=glm::log2(glm::max(1e-12f,footprint*density));
  }
  return source_sample_level(texture,uv,map,lod);
}
// The filtered read of a texture at `uv` (already transformed) and level of detail `lod`, by
// the map's GL filters and wrap; software mips stored after level 0.
SOLID_DEVICE inline glm::vec4 source_sample_level(TextureView texture,glm::vec2 uv,const SurfaceMap& map,float lod) {
  const int filter=lod<=0 ? map.mag_filter : map.min_filter;
  const bool linear=filter==9729 || filter==9985 || filter==9987;
  if(filter==9728 || filter==9729 || lod<=0)return source_level(texture,uv,map,linear);
  lod=glm::max(0.f,lod);if(filter==9984 || filter==9985)lod=glm::floor(lod+.5f);
  while(lod>=1 && (texture.width>1 || texture.height>1)) {
    if(texture.source_pixels)texture.source_pixels+=texture.width*texture.height;else texture.pixels+=texture.width*texture.height;texture.width=(texture.width+1)/2;texture.height=(texture.height+1)/2;lod-=1;
  }
  const auto a=source_level(texture,uv,map,linear);
  if((filter==9984 || filter==9985) || (texture.width==1 && texture.height==1))return a;
  if(texture.source_pixels)texture.source_pixels+=texture.width*texture.height;else texture.pixels+=texture.width*texture.height;texture.width=(texture.width+1)/2;texture.height=(texture.height+1)/2;
  return glm::mix(a,source_level(texture,uv,map,linear),glm::clamp(lod,0.f,1.f));
}
SOLID_DEVICE inline glm::vec3 source_working(const Material& m,glm::vec3 c) {
  const auto& t=m.source_to_working;return {t[0]*c.x+t[1]*c.y+t[2]*c.z,t[3]*c.x+t[4]*c.y+t[5]*c.z,t[6]*c.x+t[7]*c.y+t[8]*c.z};
}
}
#include "shader_program_shading.hpp"
namespace vecto::solid {
// OpenPBR geometry_opacity (docs/features/shader-graph.md 4.5): the Material's Opacity is a
// fractional presence every ray sees alike, times the instance's opacity (Instance::opacity).
// Alpha Mode and Alpha Cutoff choose the Filament viewport's draw pass only; the path tracer
// never reads them. A constant Opacity needs no program run (program_opacity).
SOLID_DEVICE inline float source_opacity(const TransportScene& scene,Hit hit,float footprint,const ProgramRay& ray={}) {
  const auto& instance=scene.instances[hit.instance];
  const auto& m=scene.materials[instance.material];
  const auto opacity=m.program==~0u ? m.opacity : program_opacity(scene,hit,m,m.opacity,footprint,ray);
  return instance.opacity*glm::clamp(opacity,0.f,1.f);
}
SOLID_DEVICE inline ShadingMaterial source_material(const TransportScene& scene,Hit hit,float footprint,const Material& source,
    const ProgramRay& ray={}) {
  ShadingMaterial m=source;
  const auto& instance=scene.instances[hit.instance];
  const auto color=source_color(scene.meshes[instance.mesh],hit)*source_sample(scene,hit,source.base_map,footprint);
  const auto base=source_working(source,v(source.source_color)*glm::vec3(color))*v(instance.tint);
  m.color=pod(glm::clamp(base,glm::vec3(0),glm::vec3(1)));
  m.emission=pod(source_working(source,v(source.source_emission)*glm::vec3(source_sample(scene,hit,source.emissive_map,footprint))));
  const auto data=source_sample(scene,hit,source.metal_rough_map,footprint);
  m.roughness*=data[source.metal_rough_map.secondary_channel];
  m.metalness*=data[source.metal_rough_map.channel];
  m.opacity=source_opacity(scene,hit,footprint,ray);
  m.occlusion=glm::mix(1.f,source_sample(scene,hit,source.occlusion_map,footprint)[source.occlusion_map.channel],
      source.occlusion_map.strength);
  return m;
}
SOLID_DEVICE inline bool source_backface(const TransportScene& scene,Hit hit,glm::vec3 direction) {
  const auto& instance=scene.instances[hit.instance];const auto& material=scene.materials[instance.material];
  if(!material.gltf || material.double_sided)return false;
  const auto mesh=scene.meshes[instance.mesh];const auto t=mesh.triangles[hit.triangle];
  const auto n=glm::cross(v(mesh.vertices[t.b])-v(mesh.vertices[t.a]),v(mesh.vertices[t.c])-v(mesh.vertices[t.a]));
  const auto& m=instance.world_from_local.values;const glm::vec3 x(m[0],m[4],m[8]),y(m[1],m[5],m[9]),z(m[2],m[6],m[10]);
  const auto cx=glm::cross(y,z),cy=glm::cross(z,x),cz=glm::cross(x,y);
  return glm::dot(direction,n.x*cx+n.y*cy+n.z*cz)*(glm::dot(x,cx)<0 ? -1.f : 1.f)>=0;
}
}
