#pragma once
#include <filesystem>
namespace filament {class Engine;class Texture;}
namespace vecto::renderer::gltf {
// Engine-thread, outside beginFrame/endFrame. Consumes imported source; caller owns
// returned regular texture. Materials caches it by immutable capture + slot mode.
filament::Texture* convert_artwork(filament::Engine&,filament::Texture*,unsigned mode,
    const std::filesystem::path& packages);
}
