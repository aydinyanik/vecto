#pragma once
// Lighting shared by lit 3D particles and relit Gaussian Splats in the tiled renderer
// (particles-3d.md 8.6, gaussian-splats.md 6): the 3D Layer's Area Lights as lighting.glsl reads
// them, and its environment light as nine spherical-harmonic irradiance coefficients.
#include "vecto/core/particles_3d_frame.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace vecto::renderer::particles3d {

// The 3D Layer frame: 100 document units per metre, as its path tracer and preview light it.
inline constexpr double kLayerMetresPerUnit = 0.01;
// lighting.glsl's area light record and the most lights one body reads.
inline constexpr std::uint32_t kAreaLightWords = 20, kMaximumAreaLights = 16;
// lighting.glsl's environment record: on (uint), cos and sin of the rotation, then the nine
// irradiance coefficients (RGB, gain applied).
inline constexpr std::uint32_t kEnvironmentWords = 30;

// Writes up to kMaximumAreaLights of `lights` into `words` (kAreaLightWords each, positions
// relative to `origin`); returns how many it wrote. Degenerate panels are skipped.
std::uint32_t put_area_lights(std::span<std::uint32_t> words, std::span<const core::Layer3DFrameLight> lights,
                              const core::SpatialPoint& origin);
// A Shadow Catcher's record as Gaussian Splat and particle shadows darken it (splat.glsl,
// particle_surface_shadow.glsl): centre, unit normal, unit u, unit v, half width, half height,
// Opacity; and the most catchers one body darkens.
inline constexpr std::uint32_t kCatcherRecordWords = 20, kMaximumCatcherRecords = 4;
// Writes up to kMaximumCatcherRecords of `catchers` into `words` (kCatcherRecordWords each,
// positions relative to `origin`); returns how many it wrote. Degenerate rectangles are skipped.
std::uint32_t put_shadow_catchers(std::span<std::uint32_t> words, std::span<const core::Layer3DFrameCatcher> catchers,
                                  const core::SpatialPoint& origin);
// Writes the environment record (kEnvironmentWords) of `frame`: off without an environment or
// while its irradiance is not resolved yet.
void put_environment(std::span<std::uint32_t> words, const core::Particle3DFrame& frame);

// Whether a simulated system lights any population (particle_lighting.glsl): its records then
// carry two lobe words and its table a lighting block.
[[nodiscard]] bool particle_lit(const core::Particle3DFrame&) noexcept;
// Appends the lighting block of a lit system to `table` (particle_lighting.glsl word map, with
// one look record per population); returns its offset.
std::uint32_t append_particle_lighting(std::vector<std::uint32_t>& table, const core::Particle3DFrame&);

// The environment's irradiance: coefficient i of channel c at 3i + c, in linear Rec.709 for a
// unit gain, in the environment's own (unrotated) frame of the path tracer (lighting.glsl
// environmentIrradiance). Decoded and projected on a background thread: null while that runs
// (`pending` is set) or after it failed. `wait` blocks until it finishes (final output).
[[nodiscard]] std::shared_ptr<const std::array<float, 27>> environment_irradiance(
    const core::Layer3DFrameEnvironment&, bool wait, bool& pending);

// `frame`, or a copy carrying its resolved environment irradiance (null while it decodes).
// Sets `pending` while the environment still decodes.
[[nodiscard]] std::shared_ptr<const core::Particle3DFrame> with_environment(
    const std::shared_ptr<const core::Particle3DFrame>& frame, bool wait, bool& pending);

}  // namespace vecto::renderer::particles3d
