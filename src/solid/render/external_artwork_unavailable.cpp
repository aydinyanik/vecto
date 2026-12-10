// Builds without the CUDA path tracer (Windows): no importer exists, so an artwork never
// receives file descriptors from the Vulkan export (external_interop stays false).
// The type still exists because the renderer's export entry points name it.
#include "external_artwork.hpp"

namespace vecto::solid {

ExternalArtwork::~ExternalArtwork() = default;

}  // namespace vecto::solid
