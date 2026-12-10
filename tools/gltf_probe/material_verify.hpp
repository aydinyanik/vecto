#pragma once
#include <cstdint>
#include <span>
namespace vecto::gltf_probe {
// Offline only. Background -1 is the transparent producer; 0/1 are linear composites.
void verify_material_pixels(std::span<const uint16_t> pixels, float background = -1);
}
