#pragma once
#include <string_view>
namespace vecto::renderer::detail {
// Canonical cellular lattice and nearest-feature query shared by Noise and Mosaic.
std::string_view cellular_noise_source();
}
