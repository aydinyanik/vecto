#pragma once

#include "vecto/application/svg_import.hpp"
#include "vecto/core/image_intent.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace vecto::application {

// Layered PSD/PSB placement as an import tree for CreationCommands::import_svg.
// Raster layers become images linked to the source file (ImageIntent::layer),
// folders become groups, and blend mode, opacity and visibility map onto object
// compositing. Pixels decode later through the ordinary linked-image path.
struct PsdImport final {
  SvgArtwork artwork;
  // Content the import cannot represent, reported to the user.
  std::uint32_t skipped_layers{}, masks{}, clipped{}, effects{}, unmapped_blends{};
  bool flattened{};  // Not RGB/grayscale, or layerless: the composite is placed as one image.
};

// Throws on a malformed Photoshop document; never modifies a document.
[[nodiscard]] PsdImport decode_psd(std::shared_ptr<const core::ImageOriginal> source,
                                   const std::string& locator, const std::string& name);

}  // namespace vecto::application
