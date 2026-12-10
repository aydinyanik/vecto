#pragma once
#include <cstdint>
#include <span>
namespace vecto::renderer::particles3d {
enum class Kernel { vertex, fragment, simulate, noise, forces, compact, schedule, sort, tiles, tile_output_vertex, tile_output_fragment, trails, grid, neighbours, avoid_grid, surface_bake, events, fields, splat_shadow, particle_shadow, solid_shadow, solid_depth, object_export };
std::span<const std::uint32_t> kernel_spirv(Kernel) noexcept;
}
