#pragma once
// Particle shadows (particles-3d.md 8.6, P3D-006 B): every casting 3D particle system of a 3D
// Layer deposits into one light-space opacity grid per Area Light, rebuilt each frame
// (particle_shadow.comp), which lit particles read per particle (particle_shadow_grid.glsl).
#include "vecto/core/particles_3d_frame.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace vecto::renderer::particles3d {

// particle_shadow_grid.glsl: the header words before the first column, the depth slices, and
// the most casting systems one layer's grid takes (each holds a staged slot until its draw).
inline constexpr std::uint32_t kParticleShadowHeaderWords = 648, kParticleShadowSlices = 64;
inline constexpr std::size_t kMaximumParticleShadowCasters = 8;
// The most particles one layer's grid takes from all its systems while interactive (decision
// D19): a fixed subset by identity, its optical depth scaled up to stand for the rest.
inline constexpr double kInteractiveShadowParticles = 2'000'000;

// Whether simulated system `frame` casts into its 3D Layer's particle shadow grid: a Normal
// population with Cast Shadows and Shadow Density above 0, with a lit Area Light.
[[nodiscard]] bool particle_casts_shadows(const core::Particle3DFrame& frame) noexcept;
// Whether it reads the grid: its lit populations (Receive Shadows), or it darkens the 3D Layer's
// surfaces with it (`shadow_surfaces`).
[[nodiscard]] bool particle_reads_shadows(const core::Particle3DFrame& frame) noexcept;
// Whether Gaussian Splat frame `frame` reads its 3D Layer's particle shadow grid: a relit
// capture receiving shadows, or casting (it may darken the layer's Shadow Catchers and meshes).
[[nodiscard]] bool splat_reads_particle_shadows(const core::Particle3DFrame& frame) noexcept;
// Appends `frame`'s shadow block (particle_lighting.glsl word map) to `table` when it casts or
// reads; returns its offset, 0 without one.
std::uint32_t append_particle_shadows(std::vector<std::uint32_t>& table, const core::Particle3DFrame& frame);
// The identity of what `frame` casts: its simulation through this time, its looks and placement,
// its lights and Shadow Quality; never the camera, so orbiting reuses the grid.
[[nodiscard]] std::uint64_t particle_shadow_cast_key(const core::Particle3DFrame& frame);
// The grid header with each light's static frame words (apex, axes, panel) for `lights` in
// grid space (absolute 3D Layer coordinates) at `columns` per side; the fit and the bounds are
// left zero for particle_shadow.comp.
[[nodiscard]] std::vector<std::uint32_t> particle_shadow_header(std::span<const core::Layer3DFrameLight> lights,
                                                                std::uint32_t columns);
// The grid's words: the header and every light's columns.
[[nodiscard]] std::uint64_t particle_shadow_grid_words(const std::vector<std::uint32_t>& header);

}  // namespace vecto::renderer::particles3d
