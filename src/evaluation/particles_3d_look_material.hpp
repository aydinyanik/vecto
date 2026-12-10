#pragma once

// Materials on particles (docs/features/shader-graph.md 4.3, 5.8; SG-005): the Material each
// population's appearance owner resolves, compiled for flat particles.

#include "vecto/core/particles_3d_frame.hpp"

#include <span>
#include <vector>

namespace vecto::core {

class Document;

// Fills `looks[population].material` for every population whose appearance owner (`owners`,
// empty for populations without one) resolves an enabled Material tag: its own, else a parent's
// (Emitter, then its Group, then the 3D Particle System). `origin` is the system's stable origin,
// the frame the particle Field pass and the particle kernels read World positions in. Nothing here
// is a simulation input.
void particle_3d_look_materials(const Document&, const Uuid& system, double frame, SpatialPoint origin,
                                std::span<const Uuid> owners, std::vector<Particle3DLook>& looks);

}  // namespace vecto::core
