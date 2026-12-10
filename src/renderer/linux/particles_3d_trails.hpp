#pragma once
#include "vecto/core/particles_3d_frame.hpp"
#include <cstdint>
#include <vector>
namespace vecto::renderer::particles3d {
// Trail table sections (particles-3d.md 8.8), appended to the simulation table. The render
// section (trail.glsl): Trail count T, population count G, the Connect section's offset and the
// Kaleidoscope section's offset (particles_3d_kaleidoscope.hpp, 0 without copies), then per Trail
// kTrailRenderWords + G + 6 * kParticleTrailSamples words: row offset, ring, drawn Points,
// Length, Width, Opacity, Intensity, Blend, Color mode, population filter flag, peak
// emission, five spare words, G population flags, and width, opacity and linear RGBA per
// sample along the trail. The recording section (trails.comp): T, then per Trail row
// offset, ring, entry count C, population count G and G flags, and C entries of Length,
// interval and Points, one per dispatched tick or one for all of them. The Connect section
// (connect.glsl, 8.9) follows: Connect count C, G, the total line slots K per particle, a spare
// word, then per Connect kConnectWords + G words: Maximum Connections, Connection Distance,
// Min Distance, Width, Opacity, Intensity, Blend, Color mode, linear RGBA Custom Color, Distance
// Fade, Fade Start, population filter flag, its first line slot, then G population flags.
// Returns the recording section's offset.
inline constexpr std::uint32_t kTrailRenderWords=16, kConnectWords=16;
[[nodiscard]] std::uint32_t write_trail_sections(const core::Particle3DFrame&,std::vector<std::uint32_t>& table,
    std::size_t table_begin,std::size_t window);
// Whether word row `row` of the trail history (trail_words) starts a four-word sample row.
[[nodiscard]] bool trail_sample_row(const core::Particle3DFrame&,std::uint32_t row);
// Line slots per particle of all Connect objects (the sum of their Maximum Connections).
[[nodiscard]] std::uint32_t connect_slots(const core::Particle3DFrame&);
// Tile pairs to plan for trail segments before the renderer reports the exact demand.
[[nodiscard]] std::uint64_t trail_pair_estimate(const core::Particle3DFrame&,std::uint32_t sources);
}
