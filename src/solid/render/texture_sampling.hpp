#pragma once
// Included after the shared transport math helpers, on CPU and CUDA alike.
namespace vecto::solid {
SOLID_DEVICE inline glm::vec4 texture_pixel(TextureView t,int x,int y) {
  x=glm::clamp(x,0,int(t.width)-1);y=glm::clamp(y,0,int(t.height)-1);
  const auto p=t.pixels[unsigned(y)*t.width+unsigned(x)];
  return {p.r,p.g,p.b,p.a};
}
SOLID_DEVICE inline glm::vec4 texture_bilinear(TextureView t,float u,float v0) {
  const auto x=u*float(t.width)-.5f,y=v0*float(t.height)-.5f;
  const int ix=int(glm::floor(x)),iy=int(glm::floor(y));
  return glm::mix(glm::mix(texture_pixel(t,ix,iy),texture_pixel(t,ix+1,iy),x-float(ix)),
      glm::mix(texture_pixel(t,ix,iy+1),texture_pixel(t,ix+1,iy+1),x-float(ix)),y-float(iy));
}
// Level n+1 averages 2x2 texels of level n, an odd level's last row or column twice (host_artwork.cpp,
// solid_artwork_level): its texel j covers level-n texels 2j and 2j+1. The level's normalised coordinate is
// therefore the finer one scaled by w / (2 w'), never the same (u, v): an odd level would otherwise shift
// the coarser one's content by up to half a texel toward the top left.
SOLID_DEVICE inline void next_canvas_level(TextureView& t,float& u,float& v0) {
  const unsigned width=(t.width+1)/2,height=(t.height+1)/2;
  u*=float(t.width)/float(2*width);v0*=float(t.height)/float(2*height);
  t.pixels+=t.width*t.height;t.width=width;t.height=height;
}
SOLID_DEVICE inline glm::vec4 sample_canvas(TextureView t,float u,float v0,float lod=0) {
  lod=glm::max(0.f,lod);
  while (lod>=1 && (t.width>1 || t.height>1)) {next_canvas_level(t,u,v0);lod-=1;}
  const auto a=texture_bilinear(t,u,v0);
  if (lod<=0 || (t.width==1 && t.height==1)) return a;
  next_canvas_level(t,u,v0);
  return glm::mix(a,texture_bilinear(t,u,v0),glm::min(lod,1.f));
}
SOLID_DEVICE inline glm::vec4 hit_canvas(const TransportScene& scene,Hit hit,float footprint=0) {
  const auto& instance=scene.instances[hit.instance];
  const auto& material=scene.materials[instance.material];
  const auto mesh=scene.meshes[instance.mesh];const auto triangle=mesh.triangles[hit.triangle];
  const auto p=(1-hit.u-hit.v)*v(mesh.vertices[triangle.a])+hit.u*v(mesh.vertices[triangle.b])+hit.v*v(mesh.vertices[triangle.c]);
  const auto texture=scene.textures[material.canvas_texture];
  float u=(p.x+1)*.5f, w=(p.z+1)*.5f, scale=1;
  if (instance.camera_proxy && scene.camera && scene.camera->lens_model!=~0u) {
    const auto texel=camera_proxy_texel(*scene.camera,u,w);
    u=texel.u;w=texel.v;scale=texel.scale;
  }
  float lod=0;
  if (footprint>0) {
    const auto& m=instance.world_from_local.values;
    const auto density=glm::max(float(texture.width)/(2*glm::length(glm::vec3(m[0],m[4],m[8]))),
        float(texture.height)/(2*glm::length(glm::vec3(m[2],m[6],m[10]))));
    lod=glm::log2(glm::max(1.f,footprint*density*scale));
  }
  return sample_canvas(texture,u,w,lod);
}
// A hit's coverage: the material's opacity times its instance's (Instance::opacity).
SOLID_DEVICE inline float hit_opacity(const TransportScene& scene,Hit hit,float footprint=0,const ProgramRay& ray={}) {
  const auto& instance=scene.instances[hit.instance];
  const auto& material=scene.materials[instance.material];
  if(material.gltf)return source_opacity(scene,hit,footprint,ray);
  const auto opacity=material.opacity*instance.opacity;
  return opacity*(material.canvas_texture==~0u ? 1.f : hit_canvas(scene,hit,footprint).w);
}
SOLID_DEVICE inline float hit_coverage(const TransportScene& scene,Hit hit,glm::vec3 direction,float footprint=0,
    const ProgramRay& ray={}) {
  return source_backface(scene,hit,direction) ? 0.f : hit_opacity(scene,hit,footprint,ray);
}
// The material a ray scatters from. Textures hold radiometric artwork (HDR, signed
// wide gamut); reflectance is physical only within [0,1], so the unassociated colour is
// clamped here, for scattering only.
// The instance's tint and opacity (Instance::tint, opacity) multiply the base colour and the
// opacity here, for every kind of material.
SOLID_DEVICE inline ShadingMaterial textured_material(const TransportScene& scene,Hit hit,float footprint=0,
    const ProgramRay& ray={}) {
  const auto& instance=scene.instances[hit.instance];
  const auto& source=scene.materials[instance.material];
  if(source.gltf)return source_material(scene,hit,footprint,source,ray);
  ShadingMaterial material=source;
  material.opacity*=instance.opacity;
  const auto tinted=v(material.color)*v(instance.tint);
  if (source.canvas_texture==~0u) {
    material.color=pod(glm::min(tinted,glm::vec3(1)));
    return material;
  }
  const auto pixel=hit_canvas(scene,hit,footprint);
  // Filter associated color before unassociation. Alpha is geometric coverage;
  // all OpenPBR optical properties and the independent plane tint remain intact.
  material.opacity*=pixel.w;
  material.color=pixel.w>0 ? pod(glm::clamp(tinted*glm::vec3(pixel)/pixel.w,glm::vec3(0),glm::vec3(1))) : Vec3{};
  return material;
}
// An artwork plane's premultiplied colour and coverage at a hit, radiometric (never
// clipped): what the canvas draws there. Camera rays composite it exactly in front of
// solids (transport_step.hpp) and the catcher's front/behind terms use it (film_path.hpp).
SOLID_DEVICE inline glm::vec4 artwork_color(const TransportScene& scene,Hit hit,float footprint) {
  const auto& instance=scene.instances[hit.instance];
  const auto& material=scene.materials[instance.material];
  const auto color=v(material.color)*v(instance.tint);
  const auto opacity=material.opacity*instance.opacity;
  if (material.canvas_texture==~0u) return {color*opacity,opacity};
  const auto pixel=hit_canvas(scene,hit,footprint);
  return {color*glm::vec3(pixel)*opacity,pixel.w*opacity};
}
}
