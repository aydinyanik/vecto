#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include <memory>

namespace vecto::core {
// The Emit From Splats birth table (gaussian-splats.md 8, kParticleSplatHeaderWords layout) of
// the Gaussian Splat `source` placed by `world` (object space to artboard): its splat count and
// cleanup as authored now. `previous` is returned while its words are unchanged, so the table
// is retained across steps and frame builds. nullptr when `source` is no decoded capture.
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_splat_source(const Document& document,
    const Uuid& source, const SpatialMatrix& world, const std::shared_ptr<const Particle3DShapeSource>& previous);
} // namespace vecto::core
