#pragma once
#include "lens_flare_lens_kit.hpp"
#include "vecto/core/lens_flare_presets.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace vecto::core::lens_flare_build {
// The natural-look library, one source file per gallery category. These presets come
// after the LF-5 and LF-7 ones in gallery order. Their IDs are stable (StableIds), so
// building them draws no document IDs. Each look is an optical or atmospheric
// phenomenon of its own, not a recolour of another preset.
struct PresetEntry final {
  std::string_view id, name;
  std::vector<std::string> tags;
  LensFlareLookValues (*build)(StableIds&);
};

void append_preset_entries(std::vector<LensFlarePreset>& library, std::string_view category,
                           const std::vector<PresetEntry>& entries);

void append_anamorphic_presets(std::vector<LensFlarePreset>& library);
void append_cinematic_presets(std::vector<LensFlarePreset>& library);
void append_sun_sky_presets(std::vector<LensFlarePreset>& library);
void append_practical_presets(std::vector<LensFlarePreset>& library);
void append_vintage_presets(std::vector<LensFlarePreset>& library);
void append_sci_fi_presets(std::vector<LensFlarePreset>& library);
void append_stylized_presets(std::vector<LensFlarePreset>& library);
void append_subtle_presets(std::vector<LensFlarePreset>& library);

// Every category above, in gallery order.
void append_natural_presets(std::vector<LensFlarePreset>& library);
} // namespace vecto::core::lens_flare_build
