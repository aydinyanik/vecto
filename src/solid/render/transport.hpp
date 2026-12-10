#pragma once
#include "scene.hpp"
#include "openpbr_bridge.hpp"
#include "ray_camera.hpp"
#include "ray_query.hpp"
#include "display.hpp"
#include "area_light_transport.hpp"
#include "transport_scene.hpp"

namespace vecto::solid {
SOLID_DEVICE inline DenoiserGuide add_guides(DenoiserGuide a,DenoiserGuide b) {
  return {pod(v(a.albedo)+v(b.albedo)),pod(v(a.normal)+v(b.normal))};
}
SOLID_DEVICE inline DenoiserGuide average_guide(DenoiserGuide sum,unsigned samples) {
  const auto normal=v(sum.normal);
  const auto length2=glm::dot(normal,normal);
  return {pod(v(sum.albedo)/float(samples)),pod(length2>1e-12f ? normal/glm::sqrt(length2) : glm::vec3(0))};
}
SOLID_DEVICE inline float maximum(glm::vec3 p) {return glm::max(p.x,glm::max(p.y,p.z));}
SOLID_DEVICE inline float mis(float a,float b) {return a*a/(a*a+b*b);}
SOLID_DEVICE inline float smooth_shadowing(glm::vec3 normal,glm::vec3 geometric,
    glm::vec3 outgoing,glm::vec3 incoming) {
  if (glm::dot(normal,outgoing)<0) {normal=-normal;geometric=-geometric;}
  const auto cosine=glm::dot(normal,incoming);
  if (cosine<=0) return 1;
  // Apply the same smooth shadow-terminator correction to NEE and BSDF paths.
  const auto g=glm::clamp(glm::dot(geometric,incoming)/(cosine*glm::dot(normal,geometric)),0.f,1.f);
  return g*(1+g-g*g);
}
}
#include "diced_mesh.hpp"
#include "source_texture_sampling.hpp"
#include "texture_sampling.hpp"
#include "source_normal_sampling.hpp"
namespace vecto::solid {
// `direction` is the incoming ray (zero when unknown) and `ray` what reached the hit (Light
// Path); a Material graph's Normal output, when written, is returned in `normal`
// (shader-graph.md 7.2).
SOLID_DEVICE inline ShadingMaterial hit_material(const TransportScene& scene,Hit hit,float footprint=0,
    glm::vec3 direction=glm::vec3(0),glm::vec3* normal=nullptr,const ProgramRay& ray={},
    const PathSamples* samples=nullptr,float* bevel_reach=nullptr,glm::vec3* coat_normal=nullptr) {
  auto material=textured_material(scene,hit,footprint,ray);
  material.source=scene.instances[hit.instance].material;
  // `samples`: the path's own, for Bevel's probe rays (none: Bevel keeps the shading normal).
  apply_program(scene,hit,direction,material,normal,footprint,ray,samples,bevel_reach,coat_normal);
  return material;
}
}
#include "environment_transport.hpp"
#include "ambient_occlusion.hpp"
namespace vecto::solid {
SOLID_DEVICE inline glm::vec3 hit_normal(const TransportScene& scene,Hit hit,glm::vec3* smooth=nullptr) {
  const auto& instance=scene.instances[hit.instance];
  const auto mesh=scene.meshes[instance.mesh];
  const auto triangle=mesh.triangles[hit.triangle];
  auto local=glm::cross(v(mesh.vertices[triangle.b])-v(mesh.vertices[triangle.a]),
      v(mesh.vertices[triangle.c])-v(mesh.vertices[triangle.a]));
  const auto& m=instance.world_from_local.values;
  const glm::vec3 x(m[0],m[4],m[8]),y(m[1],m[5],m[9]),z(m[2],m[6],m[10]);
  const auto cx=glm::cross(y,z),cy=glm::cross(z,x),cz=glm::cross(x,y);
  const auto handedness=glm::dot(x,cx)<0 ? -1.f : 1.f;
  const auto geometric=glm::normalize(local.x*cx+local.y*cy+local.z*cz)*handedness;
  if (smooth) {
    *smooth=geometric;
    // A diced mesh's normals are its displaced micro-vertex normals (diced_mesh.hpp).
    if (mesh.normals) {
      const auto normals=mesh.normal_triangles ? mesh.normal_triangles[hit.triangle] : triangle;
      const auto interpolated=(1-hit.u-hit.v)*v(mesh.normals[normals.a])+
          hit.u*v(mesh.normals[normals.b])+hit.v*v(mesh.normals[normals.c]);
      *smooth=glm::normalize(interpolated.x*cx+interpolated.y*cy+interpolated.z*cz)*handedness;
    }
  }
  return geometric;
}
// `layers` are the hit's per-material settings (SurfaceLayers); none keeps OpenPBR's defaults.
SOLID_DEVICE inline OpenPBR_ResolvedInputs surface_inputs(const ShadingMaterial& material,
    const SurfaceLayers* layers=nullptr) {
  auto inputs=openpbr_make_default_resolved_inputs();
  if (layers) {
    inputs.base_diffuse_roughness=layers->diffuse_roughness;
    inputs.specular_weight=layers->specular_weight;
    inputs.specular_color=v(layers->specular_color);
    inputs.coat_color=v(layers->coat_color);
    inputs.coat_roughness=layers->coat_roughness;
    inputs.coat_ior=layers->coat_ior;
    inputs.coat_darkening=layers->coat_darkening;
    inputs.thin_film_weight=layers->thin_film_weight;
    inputs.thin_film_thickness=layers->thin_film_thickness;
    inputs.thin_film_ior=layers->thin_film_ior;
  }
  inputs.base_color=v(material.color);
  inputs.base_metalness=material.metalness;
  inputs.specular_roughness=material.roughness;
  inputs.specular_ior=material.ior;
  inputs.coat_weight=material.coat;
  inputs.transmission_weight=material.transmission;
  inputs.transmission_color=v(material.transmission_color);
  inputs.transmission_depth=material.transmission_depth;
  inputs.subsurface_weight=material.subsurface_weight;
  inputs.subsurface_color=v(material.color);
  inputs.subsurface_radius=material.subsurface_radius;
  inputs.subsurface_radius_scale=glm::vec3(1);
  inputs.geometry_thin_walled=material.thin_walled;
  return inputs;
}
// The interior medium entered through this surface (openpbr_prepare_volume). Built only
// where a path enters it: most vertices never need it, and the lobes do not use it.
SOLID_DEVICE inline OpenPBR_HomogeneousVolume surface_volume(const ShadingMaterial& material) {
  OpenPBR_PreparedBsdf prepared;
  OpenPBR_VolumeDerivedProps derived;
  openpbr_prepare_volume(surface_inputs(material),derived,prepared,true);
  return prepared.volume;
}
// openpbr_prepare without its volume and emission stages. The lobes read only these
// derived properties, set exactly as openpbr_prepare_volume sets them; emission is
// taken from the material directly.
SOLID_DEVICE inline const SurfaceLayers* surface_layers(const TransportScene& scene,const ShadingMaterial& material) {
  return material.source!=~0u ? &scene.materials[material.source].layers : nullptr;
}
SOLID_DEVICE inline OpenPBR_PreparedBsdf prepare_surface(const TransportScene& scene,const ShadingMaterial& material,
    glm::vec3 normal,glm::vec3 coat_normal,glm::vec3 view,glm::vec3 throughput) {
  auto inputs=surface_inputs(material,surface_layers(scene,material));
  inputs.geometry_basis=openpbr_make_basis(normal);
  // OpenPBR geometry_coat_normal: the coat keeps the shading normal a Material graph's Normal
  // output does not bend (shader-graph.md 5.7).
  inputs.geometry_coat_basis=material.coat>0 ? openpbr_make_basis(coat_normal) : inputs.geometry_basis;
  OpenPBR_VolumeDerivedProps derived;
  const bool thin_subsurface=inputs.subsurface_weight>0.0f && inputs.geometry_thin_walled;
  derived.thin_wall_subsurface_color=thin_subsurface ? inputs.subsurface_color : glm::vec3(0.0f);
  derived.thin_wall_subsurface_anisotropy=thin_subsurface ? inputs.subsurface_scatter_anisotropy : 0.0f;
  derived.transmission_tint=inputs.transmission_weight>0.0f &&
      (inputs.transmission_depth==0.0f || inputs.geometry_thin_walled) ? inputs.transmission_color : glm::vec3(1.0f);
  OpenPBR_PreparedBsdf prepared;
  // Selected-space throughput controls channel/lobe sampling. Thin film evaluates its
  // interference at the representative RGB wavelengths; dispersion is not exposed.
  openpbr_prepare_lobes(inputs,derived,prepared,throughput,OpenPBR_BaseRgbWavelengths_nm,OpenPBR_VacuumIor,view);
  return prepared;
}
}
#include "surface_bsdf.hpp"
#include "transport_state.hpp"
#include "transport_step.hpp"
namespace vecto::solid {
// Embree drives exactly the same suspension points as native CUDA shading.
// Roulette and per-type bounce budgets end paths; traversal batches only suspend them.
// The result is premultiplied: alpha is camera coverage (see TransportState::covered).
template<class Intersector>
SOLID_DEVICE Pixel trace_radiance(const TransportScene& scene,CameraRay ray,
    Intersector intersect,DenoiserGuide* guide=nullptr,Hit first_hit={}) {
  auto state=begin_transport(ray,kVisibilityCamera);
  for (;;) {
    const auto hit=first_hit.triangle!=~0u ? first_hit :
        intersect(state.query);
    first_hit={};
    if (!advance_transport(scene,state,hit)) break;
  }
  if (guide) *guide=state.guide;
  return transport_sample(state);
}
template<class Intersector>
SOLID_DEVICE Pixel trace_path(const TransportScene& scene,const RayCamera& camera,unsigned x,unsigned y,
    unsigned width,unsigned height,unsigned sample,Intersector intersect,DenoiserGuide* guide=nullptr) {
  return trace_radiance(scene,camera_ray(camera,x,y,width,height,sample),intersect,guide);
}
}
