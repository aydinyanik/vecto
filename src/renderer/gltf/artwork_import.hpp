#pragma once
#include "vulkan_resources.hpp"
#include <backend/platforms/VulkanPlatform.h>
namespace vecto::solid {struct ExternalArtwork;}
namespace filament {class Engine;class Texture;}
namespace vecto::renderer::gltf {
class FramePlatform;
filament::Texture* import_raw_field(FramePlatform&,filament::Engine&,std::shared_ptr<const solid::ExternalArtwork>);
// An exported artwork capture as a sampled external RGBA16F texture the caller owns
// (convert_artwork consumes it into a regular texture).
filament::Texture* import_artwork_texture(FramePlatform&,filament::Engine&,std::shared_ptr<const solid::ExternalArtwork>,
    unsigned width,unsigned height);
// Worker GPU copy with the Filament driver quiescent. The handle owns the sampled copy until Filament retires it.
struct ArtworkImage final : filament::backend::Platform::ExternalImage {
  explicit ArtworkImage(std::shared_ptr<const solid::ExternalArtwork>);
  bool allow_signed{};
  ~ArtworkImage() override;
  std::shared_ptr<const solid::ExternalArtwork> source;
  mutable Image copy;
  mutable VkDevice device{};
};
filament::backend::VulkanPlatform::ImageData import_artwork(
    const filament::backend::VulkanPlatform&,const ArtworkImage&,
    const std::function<std::shared_ptr<void>(VkDeviceSize)>&);
}
