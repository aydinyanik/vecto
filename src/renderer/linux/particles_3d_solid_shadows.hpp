#pragma once
// Solids casting onto 3D particles (particles-3d.md 8.6, P3D-006 C): the 3D Layer's solid shadow
// layer (particle_shadow_grid.glsl particleSolidShadow, built by solid_shadow.comp).
#include "../particles_3d_solid_casters.hpp"
#include "vecto/core/particles_3d_frame.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace vecto::renderer::particles3d {

// The solid layer's header for `casters` under `lights` at `columns` per side: the particle
// layer's light frames with no slices, each fitted on the host to the casters' bounds as the
// light sees them (word 10 stays 0 for a light nothing blocks). Its first column word is the
// header's end; a copy placed elsewhere rewrites it.
[[nodiscard]] std::vector<std::uint32_t> solid_shadow_header(const ParticleSolidCasters& casters,
                                                             std::span<const core::Layer3DFrameLight> lights,
                                                             std::uint32_t columns);
// The layer's words: its header and one word per light column.
[[nodiscard]] std::uint64_t solid_shadow_words(const std::vector<std::uint32_t>& header);

}  // namespace vecto::renderer::particles3d
