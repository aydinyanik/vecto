#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include <memory>

namespace vecto::core {
// The Image-mode birth table (4.2) of the still image or paint layer `source`, in its own
// local frame (kParticleImage* layout in particles_3d_frame.hpp): its pixels averaged into
// at most kParticleImageCells cells, each weighted by `weight`. nullptr when nothing births
// (no such source, a video, or no weight anywhere). Throws while the image's pixels are
// still decoding, so no history is retained without them. Tables are retained across
// frame builds while the pixels and weight are unchanged.
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_image_source(const Document& document,
    const Uuid& source, Particle3DImageWeight weight, const ImagePixelResolver& images, std::size_t maximum_bytes);
} // namespace vecto::core
