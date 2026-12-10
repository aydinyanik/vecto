#pragma once
#include "vecto/core/particles_3d_frame.hpp"

namespace vecto::core {
// Appends one canonical, key-bounded interval; endpoint snapshots already use
// the document's shared animation sampler. No per-particle work occurs here.
[[nodiscard]] Particle3DBirthSegment particle_3d_birth_segment(const Document& first,
    const Document& last,const Uuid& emitter,const Uuid& system,SpatialPoint origin,
    double start,double end,const SpatialMatrix* local_birth_frame,std::size_t maximum_bytes);
[[nodiscard]] std::size_t particle_3d_birth_bytes(const Particle3DBirthMotion&);
} // namespace vecto::core
