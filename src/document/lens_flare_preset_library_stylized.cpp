#include "lens_flare_preset_library_catalog.hpp"

namespace vecto::core::lens_flare_build {
namespace {
// Light painted wet on wet: an uneven stain with hues bleeding into each other and no
// hard core.
LensFlareLookValues watercolour_bloom(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 0, 1, .5), {}};
  LensKit lens(look, &ids, 367);
  auto& wash = lens.bloom("Wash", 1, 0, 360, 1.6, 1.4, rgb(255, 255, 255));
  lens.ramp(wash, {{0, rgb(255, 244, 220)}, {.3, rgb(255, 196, 160)}, {.6, rgb(235, 130, 150)}, {1, rgb(110, 80, 170)}});
  auto& bleed = lens.ghost("Bleed", .2, .85, 200, rgb(255, 190, 160));
  bleed.edge = .1;
  bleed.edge_wobble = 1;
  bleed.softness = .8;
  bleed.fill = .35;
  auto& far = lens.ghost("Far Bleed", .08, .62, 150, rgb(150, 215, 215));
  far.edge = 0;
  far.edge_wobble = 1;
  far.softness = 1;
  far.fill = .4;
  far.fill_gradient = -.6;
  lens.bloom("Heart", .6, 12, 90, .4, 2.4, rgb(255, 250, 235));
  return look;
}
} // namespace

void append_stylized_presets(std::vector<LensFlarePreset>& library) {
  append_preset_entries(library, "Stylized/Cel",
                        {
                            {"watercolour_bloom", "Watercolour Bloom", {"painted", "soft", "pastel"}, watercolour_bloom},
                        });
}
} // namespace vecto::core::lens_flare_build
