#include "lens_flare_preset_library_catalog.hpp"

#include <utility>

namespace vecto::core::lens_flare_build {
void append_preset_entries(std::vector<LensFlarePreset>& library, std::string_view category,
                           const std::vector<PresetEntry>& entries) {
  for (const auto& entry : entries) {
    StableIds ids(entry.id);
    auto look = entry.build(ids);
    LensFlarePreset preset;
    preset.id = std::string(entry.id);
    preset.name = std::string(entry.name);
    preset.category = std::string(category);
    preset.tags = entry.tags;
    preset.builtin = true;
    preset.values.look = std::move(look.look);
    preset.values.elements = std::move(look.elements);
    library.push_back(std::move(preset));
  }
}

void append_natural_presets(std::vector<LensFlarePreset>& library) {
  append_anamorphic_presets(library);
  append_cinematic_presets(library);
  append_sun_sky_presets(library);
  append_practical_presets(library);
  append_vintage_presets(library);
  append_sci_fi_presets(library);
  append_stylized_presets(library);
  append_subtle_presets(library);
}
} // namespace vecto::core::lens_flare_build
