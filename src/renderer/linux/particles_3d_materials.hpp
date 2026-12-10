#pragma once
// Materials on flat particles (docs/features/shader-graph.md 5.8, 7.4; SG-005): the Material
// records the kernels read through particle_material.glsl.
#include "vecto/core/particles_3d_frame.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>
namespace vecto::renderer::particles3d {
// True when a look of `frame` resolves a Material: the frame then draws with the Material
// pipelines (specialization constant kParticleMaterial on).
[[nodiscard]] bool particle_materials(const core::Particle3DFrame&) noexcept;
// Appends one Material record per look with a Material, with its program words and pool, and
// writes the record's offset into look word 10 of `looks` (the first look record; `stride`
// words each). Looks without a Material keep 0 there.
void append_particle_materials(const core::Particle3DFrame&,std::vector<std::uint32_t>& table,
    std::size_t looks,std::size_t stride);
} // namespace vecto::renderer::particles3d
