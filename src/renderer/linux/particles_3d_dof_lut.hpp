#pragma once
#include <cstdint>
#include <span>
namespace vecto::renderer::particles3d {
// Half-packed Disc[33][33][257], then Point/Glow[65][257]; shader owns coordinates.
// Generated offline; runtime only uploads this immutable renderer-owned data.
[[nodiscard]] std::span<const std::uint32_t> dof_lut() noexcept;
}
