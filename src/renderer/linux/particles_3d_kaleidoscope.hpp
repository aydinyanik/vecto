#pragma once
#include "vecto/core/particles_3d_frame.hpp"
#include <cstdint>
#include <string>
#include <vector>
namespace vecto::renderer::particles3d {
// Kaleidoscope copies (particles-3d.md 8.10). Every particle is drawn `copies` times; the
// depth sort, projection and Trail and Connect segments address copy c of particle slot s
// by the handle c * capacity + s (kaleidoscope.glsl).
//
// The table section (kaleidoscope.glsl): copies C, clip flag (some copy is cut by planes),
// chain count H, population count G, then G chain indices (~0u: the population has no
// Kaleidoscope), then per chain its entries' table offset and copy count, then the entries.
// An entry holds, for world-space then local-space particles, kKaleidoscopeSpaceWords words:
// the copy's 3x4 matrix in that state space (rows), the plane count, a reflection flag, two
// spare words and
// kParticle3DKaleidoscopePlanes unit planes on source positions (a point is kept when every
// plane gives n.x + d >= 0).
inline constexpr std::uint32_t kKaleidoscopeSpaceWords = 16 + 4 * std::uint32_t(core::kParticle3DKaleidoscopePlanes);
inline constexpr std::uint32_t kKaleidoscopeEntryWords = 2 * kKaleidoscopeSpaceWords;
// The rank field of trail tile pairs holds 24 bits: handles index at most this many entries.
inline constexpr std::uint64_t kKaleidoscopeHandleLimit = 1ULL << 24;

struct KaleidoscopePlan final {
  std::uint32_t copies{1}; // C: copies per particle slot, the largest chain's count.
  bool clips{};            // Some copy is cut by a plane: projection records carry clip words.
  std::string diagnostic;  // Kaleidoscopes left out to stay within the chain limits.
};
// The copies of `frame`, deterministic per frame: at most kParticle3DKaleidoscopeCopies per
// chain. The draw refuses particle slots times copies past kKaleidoscopeHandleLimit.
[[nodiscard]] KaleidoscopePlan kaleidoscope_plan(const core::Particle3DFrame& frame);
// Appends the table section of `frame`'s copies; returns its offset, 0 without copies.
[[nodiscard]] std::uint32_t append_kaleidoscope_section(const core::Particle3DFrame& frame, std::vector<std::uint32_t>& table);
}  // namespace vecto::renderer::particles3d
