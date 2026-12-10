#pragma once
// NVIDIA import of presenter artwork (Vulkan external memory) into a canvas texture.
#include "cuda_wavefront.hpp"
#include "external_artwork.hpp"
#include "vecto/core/rendering_space.hpp"

namespace vecto::solid {
// Imports `source` into the current CUDA context, waits for its ready semaphore on
// `stream` (the first import only), converts the image into `levels` (CanvasTexture
// layout: Pixels in `space`, contiguous mips down to 1x1) and releases the import
// after the stream finishes. GPU to GPU; nothing is read back. Throws on failure.
void convert_external_artwork(const CudaWavefront& kernels, const ExternalArtwork& source,
    core::RenderingSpace space, CUstream stream, Buffer& levels,unsigned mode=0);
// Pixels in a level chain of a width x height base level.
[[nodiscard]] std::size_t artwork_level_pixels(unsigned width, unsigned height) noexcept;
}
