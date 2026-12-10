#pragma once
#include "scene.hpp"
#include "environment_map.hpp"
#include <cmath>
#include <stdexcept>

namespace vecto::solid {
inline Vec3 convert_rgb(Vec3 value,color::RgbMatrix matrix) {
  const auto result=color::transform_rgb(matrix,{value.x,value.y,value.z});
  return {float(result[0]),float(result[1]),float(result[2])};
}
// Linear associated RGB: matrices commute with alpha association. Never clamp
// signed or HDR film data; coverage is not a color component.
inline Pixel convert_pixel(Pixel value,color::RgbMatrix matrix) {
  const auto rgb=convert_rgb({value.r,value.g,value.b},matrix);
  return {rgb.x,rgb.y,rgb.z,value.a};
}
inline void validate_physical_colors(const std::vector<Material>& materials,Vec3 low,Vec3 high) {
  const auto valid=[](Vec3 rgb,bool reflectance) {
    for (float channel : {rgb.x,rgb.y,rgb.z})
      if (!std::isfinite(channel) || channel < -1e-6f || (reflectance && channel>1.000001f))
        throw std::runtime_error("Color is outside the physical RGB range in the selected rendering space");
  };
  for (const auto& material:materials) {
    valid(material.color,true); valid(material.transmission_color,true); valid(material.emission,false);
    valid(material.layers.specular_color,true); valid(material.layers.coat_color,true);
  }
  valid(low,false); valid(high,false);
}
// Convert numbers, then install the new basis atomically. Physical material
// inputs outside [0,1] (or negative radiance) are rejected, never silently clipped.
// Signed/unbounded film conversion above is independent of this input policy.
inline void convert_scene_colors(Scene& scene,color::LinearRgbSpace source,core::RenderingSpace target) {
  if (core::rendering_space_name(target).empty()) throw std::runtime_error("Unsupported rendering space");
  const auto matrix=color::rgb_transform(source,color::rendering_rgb_space(target));
  auto materials=scene.materials;
  for (auto& material:materials) {
    if(material.gltf) {
      const auto gltf_source=color::rgb_transform(color::LinearRgbSpace::rec709,color::rendering_rgb_space(target));
      for(unsigned i=0;i<9;++i)material.source_to_working[i]=gltf_source.m[i];
    }
    material.color=convert_rgb(material.color,matrix);
    material.transmission_color=convert_rgb(material.transmission_color,matrix);
    material.emission=convert_rgb(material.emission,matrix);
    material.layers.specular_color=convert_rgb(material.layers.specular_color,matrix);
    material.layers.coat_color=convert_rgb(material.layers.coat_color,matrix);
  }
  const auto low=convert_rgb(scene.environment_low,matrix), high=convert_rgb(scene.environment_high,matrix);
  auto environments=scene.environments;
  for (auto& environment:environments)
    if (environment.map) environment.map=convert_environment(*environment.map,matrix);
  auto textures=scene.textures;
  for (auto& texture:textures) {
    auto converted=std::make_shared<CanvasTexture>(*texture);converted->rendering_space=target;
    if (!converted->source_data && !converted->artwork_mode) for (auto& pixel:converted->pixels) pixel=convert_pixel(pixel,matrix);
    texture=std::move(converted);
  }
  validate_physical_colors(materials,low,high);
  scene.materials=materials; scene.environment_low=low; scene.environment_high=high;
  scene.environments=std::move(environments);
  scene.textures=std::move(textures);
  scene.rendering_space=target;
}
inline void convert_scene_rendering_space(Scene& scene,core::RenderingSpace target) {
  convert_scene_colors(scene,color::rendering_rgb_space(scene.rendering_space),target);
}
inline color::RgbMatrix rendering_to_rec709(core::RenderingSpace space) {
  return color::rgb_transform(color::rendering_rgb_space(space),color::LinearRgbSpace::rec709);
}
} // namespace vecto::solid
