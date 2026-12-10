#pragma once
#include "scene.hpp"
#include "color.hpp"
#include "primary_composition.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace vecto::solid {
// Called on validated snapshots, never per ray. Catcher baseline traversal must
// still identify and skip ordinary objects, even when their coverage is opaque.
inline bool opaque_shadow_scene(const Scene& scene) {
  std::vector<bool> checked(scene.textures.size());
  for (const auto& instance:scene.instances) {
    if (!(instance.visibility_mask & kVisibilityPhysical)) continue;
    const auto& material=scene.materials[instance.material];
    // An object hidden from some secondary rays must be identified at its hits (Instance::hidden_rays).
    if (instance.hidden_rays) return false;
    if (material.gltf || instance.shadow_catcher || material.opacity!=1.f || instance.opacity!=1.f) return false;
    if (material.canvas_texture==~0u || checked[material.canvas_texture]) continue;
    const auto& texture=*scene.textures[material.canvas_texture];
    // Presenter artwork may exist only on the GPU: without verified host pixels its
    // coverage is unknown, so shadows must evaluate its alpha.
    if (texture.pixels.empty()) return false;
    if (!std::all_of(texture.pixels.begin(),texture.pixels.end(),[](Pixel pixel) {return pixel.a==1.f;})) return false;
    checked[material.canvas_texture]=true;
  }
  return true;
}
// Whether every instance has a nonzero source identity that no other instance has. One table
// for the whole scene: a scene of object particles has a million instances.
inline bool unique_source_ids(const std::vector<Instance>& instances) {
  if (instances.empty()) return true;
  // Open addressing at no more than half load; zero marks a free slot.
  const auto slots=std::bit_ceil(instances.size()*2);
  const auto shift=64-std::countr_zero(slots);
  std::vector<std::uint64_t> table(slots);
  for (const auto& instance : instances) {
    const auto id=instance.source_id;
    if (!id) return false;
    auto slot=std::size_t((id*0x9e3779b97f4a7c15ull)>>shift);
    while (table[slot]) {
      if (table[slot]==id) return false;
      slot=(slot+1)&(slots-1);
    }
    table[slot]=id;
  }
  return true;
}
// Validate the owned snapshot once, before either native adapter sees it.
inline void validate_scene(const Scene& scene) {
  if (core::rendering_space_name(scene.rendering_space).empty()) throw std::runtime_error("Unsupported rendering space");
  if (scene.materials.empty()) throw std::runtime_error("Solid scene needs surface materials");
  validate_physical_colors(scene.materials,scene.environment_low,scene.environment_high);
  std::size_t texels=0,source_pixels=0;
  for (const auto& texture:scene.textures) {
    if (!texture || texture->rendering_space!=scene.rendering_space || !texture->width || !texture->height ||
        texture->width>kArtworkMaxSide || texture->height>kArtworkMaxSide)
      throw std::runtime_error("Invalid canvas texture identity");
    unsigned w=texture->width,h=texture->height;std::size_t size=0;
    for (;;) {size+=std::size_t(w)*h;if (w==1 && h==1) break;w=(w+1)/2;h=(h+1)/2;}
    if (scene.primary && (texture==scene.primary->prefix || texture==scene.primary->receiver_backdrop)) {
      if (size>kOutputTexelBudget) throw std::runtime_error("3D Layer prefix exceeds its texture budget");
    } else if(texture->source_data) source_pixels+=std::size_t(texture->width)*texture->height;
    else if(!texture->material_channel) texels+=size;  // A Material channel: RenderBudget's (MAT-013).
    // Presenter artwork may arrive only as GPU memory (converted by the NVIDIA renderer).
    if (texture->source_data ? texture->source_pixels.size()!=size :
        (texture->pixels.size()!=size && !(texture->pixels.empty() && texture->external)))
      throw std::runtime_error("Invalid canvas mip storage");
  }
  // Bounded by texels, never by plane count (planes share a budget, see solid_frame_input.hpp).
  if(scene.source_pixel_budget>kSourceMaterialPixelBudget || source_pixels>scene.source_pixel_budget)
    throw std::runtime_error("Source materials exceed their texture budget");
  if (scene.texel_budget>kOutputTexelBudget || texels>scene.texel_budget)
    throw std::runtime_error("Canvas textures exceed their memory budget");
  for (const auto& material:scene.materials) {
    if (!std::isfinite(material.subsurface_weight) || material.subsurface_weight<0 || material.subsurface_weight>1 ||
        !std::isfinite(material.subsurface_radius) || material.subsurface_radius<.0001f || material.subsurface_radius>10000)
      throw std::runtime_error("Invalid subsurface scattering settings");
    if (!std::isfinite(material.ao_strength) || material.ao_strength<0 || material.ao_strength>1 ||
        !std::isfinite(material.ao_radius) || material.ao_radius<0 || material.ao_radius>10000)
      throw std::runtime_error("Invalid artistic AO settings");
    const auto& layers=material.layers;
    const auto unit=[](float value) { return std::isfinite(value) && value>=0 && value<=1; };
    if (!unit(layers.diffuse_roughness) || !unit(layers.specular_weight) || !unit(layers.coat_roughness) ||
        !unit(layers.coat_darkening) || !unit(layers.thin_film_weight) ||
        !std::isfinite(layers.coat_ior) || layers.coat_ior<1 || layers.coat_ior>3 ||
        !std::isfinite(layers.thin_film_ior) || layers.thin_film_ior<1 || layers.thin_film_ior>3 ||
        !std::isfinite(layers.thin_film_thickness) || layers.thin_film_thickness<0 || layers.thin_film_thickness>2 ||
        !std::isfinite(material.transmission_depth) || material.transmission_depth<0 || material.transmission_depth>10000)
      throw std::runtime_error("Invalid OpenPBR layer settings");
    if (!std::isfinite(material.displacement_scale) || !std::isfinite(material.displacement_midlevel) ||
        !std::isfinite(material.displacement_offset))
      throw std::runtime_error("Invalid displacement scale");
    for (const auto* map:{&material.base_map,&material.metal_rough_map,&material.normal_map,&material.emissive_map,&material.occlusion_map,
                           &material.program_mapping}) {
      if (map->texture!=~0u && (map->texture>=scene.textures.size() || map->uv>1))
        throw std::runtime_error("Invalid source material texture binding");
      if(map->field_texture!=~0u && (map->field_texture>=scene.textures.size() ||
          !scene.textures[map->field_texture]->field_source || !std::isfinite(map->field_minimum) || !std::isfinite(map->field_extent) || !std::isfinite(map->field_minimum_v) || !std::isfinite(map->field_extent_v) || !std::isfinite(map->field_minimum_rotation) || !std::isfinite(map->field_extent_rotation)))
        throw std::runtime_error("Invalid Material Field binding");
      if(map->field_scale_texture!=~0u && (map->field_scale_texture>=scene.textures.size() ||
          !scene.textures[map->field_scale_texture]->field_source || !std::isfinite(map->field_scale_minimum[0]) || !std::isfinite(map->field_scale_minimum[1]) || !std::isfinite(map->field_scale_extent[0]) || !std::isfinite(map->field_scale_extent[1])))
        throw std::runtime_error("Invalid Material Scale Field binding");
    }
    if (material.canvas_texture!=~0u && material.canvas_texture>=scene.textures.size())
      throw std::runtime_error("Missing canvas texture binding");
  }
  if (scene.lights.size()>64) throw std::runtime_error("Too many solid area lights");
  if (scene.environments.size()>8) throw std::runtime_error("Too many solid environments");
  for (const auto& environment:scene.environments) {
    if (!std::isfinite(environment.gain) || environment.gain<0 || !std::isfinite(environment.rotation))
      throw std::runtime_error("Invalid environment settings");
    if (const auto* map=environment.map.get(); map && (!map->width || map->width>4096 || map->width!=2*map->height ||
        map->pixels.size()!=std::size_t(map->width)*map->height || map->sampling.size()!=map->pixels.size()))
      throw std::runtime_error("Invalid environment map storage");
  }
  for (std::size_t n=0;n<scene.lights.size();++n) {
    const auto& light=scene.lights[n];
    const auto length2=light.normal.x*light.normal.x+light.normal.y*light.normal.y+light.normal.z*light.normal.z;
    if (!std::isfinite(light.area) || light.area<=0 || !std::isfinite(length2) || std::abs(length2-1)>1e-4f ||
        light.instance>=scene.instances.size() || scene.instances[light.instance].light_index!=n)
      throw std::runtime_error("Invalid solid area light binding");
  }
  if (scene.meshes.empty() || scene.instances.empty() || scene.instances.size()>0x1000000u)
    throw std::runtime_error("Solid scene needs meshes and addressable instances");
  for (const auto& shared : scene.meshes) {
    if (!shared) throw std::runtime_error("Missing solid mesh");
    const auto& mesh=*shared;
    if (mesh.vertices.empty() || mesh.triangles.empty() ||
        mesh.vertices.size()>std::numeric_limits<unsigned>::max() ||
        mesh.triangles.size()>std::numeric_limits<unsigned>::max())
      throw std::runtime_error("Invalid solid mesh size");
    if (!mesh.surface.empty() && mesh.surface.size()!=mesh.vertices.size())
      throw std::runtime_error("Source surface attributes do not match vertices");
    if (mesh.normal_triangles.empty() && !mesh.normals.empty() && mesh.normals.size()!=mesh.vertices.size())
      throw std::runtime_error("Solid smooth normals do not match vertices");
    if (!mesh.normal_triangles.empty() && mesh.normal_triangles.size()!=mesh.triangles.size())
      throw std::runtime_error("Solid normal indices do not match triangles");
    for (const auto t:mesh.normal_triangles)
      if (t.a>=mesh.normals.size() || t.b>=mesh.normals.size() || t.c>=mesh.normals.size())
        throw std::runtime_error("Invalid solid normal index");
    for (const auto n:mesh.normals) {
      const auto length2=n.x*n.x+n.y*n.y+n.z*n.z;
      if (!std::isfinite(length2) || std::abs(length2-1)>1e-4f)
        throw std::runtime_error("Solid smooth normals must be finite unit vectors");
    }
    for (const auto& triangle : mesh.triangles)
      if (triangle.a>=mesh.vertices.size() || triangle.b>=mesh.vertices.size() || triangle.c>=mesh.vertices.size())
        throw std::runtime_error("Solid triangle references a missing vertex");
  }
  if (!std::isfinite(scene.dicing_rate) || !(scene.dicing_rate>0))
    throw std::runtime_error("Invalid Dicing Rate");
  if (!unique_source_ids(scene.instances))
    throw std::runtime_error("Invalid solid instance identity or binding");
  for (const auto& instance : scene.instances) {
    if (!instance.visibility_mask || (instance.visibility_mask & ~kVisibilityBoth))
      throw std::runtime_error("Invalid solid instance visibility mask");
    if (instance.mesh>=scene.meshes.size() || instance.material>=scene.materials.size() ||
        (instance.light_index!=~0u && instance.light_index>=scene.lights.size()))
      throw std::runtime_error("Invalid solid instance identity or binding");
    for (const float channel : {instance.tint.x,instance.tint.y,instance.tint.z})
      if (!std::isfinite(channel) || channel<0)
        throw std::runtime_error("Invalid solid instance tint");
    if (!(instance.opacity>=0 && instance.opacity<=1))
      throw std::runtime_error("Invalid solid instance opacity");
    for (float value : instance.world_from_local.values) if (!std::isfinite(value))
      throw std::runtime_error("Nonfinite solid instance transform");
    if (!invertible_transform(instance.world_from_local))
      throw std::runtime_error("Singular solid instance transform");
  }
}
} // namespace vecto::solid
