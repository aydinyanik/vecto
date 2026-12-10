#pragma once
#include "vecto/core/lens_flare_presets.hpp"

#include <vector>

namespace vecto::core::lens_flare_build {
// The LF-5 built-in presets (lens_flare_preset_library_textured.cpp): looks with
// Textured elements and the Lens Surface Library textures, appended to the library in
// gallery order. Their IDs are stable (StableIds), so they draw no document IDs.
void append_textured_presets(std::vector<LensFlarePreset>& library);
} // namespace vecto::core::lens_flare_build
