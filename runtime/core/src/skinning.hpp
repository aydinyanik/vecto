#pragma once

// GAME-010: helpers of the mesh attachment output (skinning.cpp).

#include "vecto_runtime/character.hpp"

#include <cstddef>

namespace vecto_runtime {

// Output sizes that hold a region quad for every slot plus every mesh attachment of the
// character at once: an upper bound of any pose's vertices and indices.
void mesh_output_reserve(const Character& character, std::size_t& vertices, std::size_t& indices) noexcept;

}  // namespace vecto_runtime
