#pragma once
#include "vecto/core/lens_flare_presets.hpp"

#include <vector>

namespace vecto::core::lens_flare_build {
// The LF-7 built-in presets (lens_flare_preset_library_elements.cpp): looks that show
// the element improvements (the ray block, detached and split streaks, hollow glows,
// textured ghosts, Lens Orbs and Chroma Fans), appended after the LF-5 presets in
// gallery order. Their IDs are stable (StableIds), so they draw no document IDs.
void append_element_presets(std::vector<LensFlarePreset>& library);
} // namespace vecto::core::lens_flare_build
