#include "lens_flare_preset_library_catalog.hpp"

namespace vecto::core::lens_flare_build {
namespace {
// Light scattering back through colour negative: a small white core with a tight red
// edge, and nothing else from the lens. The scatter lives in the film, so each frame holds its
// own exposure at the camera's rate, steadier than Super 8, and the red edge wavers more slowly.
LensFlareLookValues film_halation(StableIds& ids) {
  LensFlareLookValues look{macros(.95, 1, 0, 0, .4), {}};
  LensKit lens(look, &ids, 373);
  lens.flicker(.16, 24, LensFlareFlickerStyle::twitchy);
  lens.bloom("Core", .9, 8, 70, .4, 3, rgb(255, 250, 244));
  auto& halation = lens.bloom("Halation", .55, 0, 150, 1.4, 2.6, rgb(255, 255, 255));
  halation.inner_radius = 14;
  halation.inner_softness = 30;
  halation.shimmer = .45;
  halation.shimmer_speed = 3;
  lens.ramp(halation, {{0, rgb(255, 120, 60)}, {.5, rgb(230, 50, 30)}, {1, rgb(120, 10, 20)}});
  lens.veil("Veil", .05, 240, rgb(255, 90, 50));
  return look;
}

// A modern multi-coated lens: faint, crisp, cool reflections that lose most of their light at
// every bounce, a nine-blade aperture and almost no veil.
LensFlareLookValues coated_glass(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 0, 1, 1), {}};
  LensKit lens(look, &ids, 421);
  auto& glass = lens.image_ghost("Coated", .45);
  glass.count = 6;
  glass.bounces = 3;
  glass.bounce_energy = .35;
  glass.ghost_blur = 9;
  glass.blades = 9;
  glass.roundness = .3;
  glass.veil = .03;
  glass.chromatic_spread = .3;
  glass.curvature = .2;
  lens.ramp(glass, {{0, rgb(140, 255, 170)}, {.5, rgb(190, 150, 255)}, {1, rgb(120, 230, 230)}});
  return look;
}
} // namespace

void append_subtle_presets(std::vector<LensFlarePreset>& library) {
  append_preset_entries(library, "Subtle",
                        {
                            {"film_halation", "Film Halation", {"film", "red", "small"}, film_halation},
                            {"coated_glass", "Coated Glass", {"reflections", "image", "clean"}, coated_glass},
                        });
}
} // namespace vecto::core::lens_flare_build
