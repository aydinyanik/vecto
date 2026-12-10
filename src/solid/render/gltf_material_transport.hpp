#pragma once
#include "gltf_mesh_transport.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
namespace vecto::solid {
class SolidResourceStore;
void bind_gltf_material(Material&,const SolidFrameObject&,Scene&,SolidResourceStore&,const std::vector<SolidMaterialArtwork>& = {});

// The model textures of a frame's objects, each counted once, for Scene::source_texture_level.
class SourceTextureSizes final {
 public:
  // Adds the textures `object`'s Material reads that were not added before.
  void add(const SolidFrameObject& object);
  // The fewest mip levels to drop from every texture so that all of them fit `budget` pixels
  // together; 0 when they fit as they are. Textures cannot shrink below one pixel each.
  [[nodiscard]] unsigned level(std::size_t budget) const noexcept;

 private:
  std::vector<std::string> seen_;
  std::vector<std::array<std::uint32_t,2>> sizes_;
};
}
