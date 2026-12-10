#include "lens_flare_preset_library_catalog.hpp"

namespace vecto::core::lens_flare_build {
namespace {
// A pinhole has no glass, so no ghosts: only the soft diffraction disc and its evenly
// spaced Airy rings.
LensFlareLookValues pinhole_airy(StableIds& ids) {
  LensFlareLookValues look{macros(.95, 1, 0, .2, 1), {}};
  LensKit lens(look, &ids, 347);
  lens.surface_mix(.5, .1, 0, .05, .3);
  lens.bloom("Disc", .8, 13, 90, .45, 2.8, rgb(255, 240, 220));
  lens.veil("Veil", .1, 620, rgb(255, 210, 170));
  const double amounts[]{.16, .1, .06, .036};
  const double radii[]{62, 112, 160, 206};
  for (int i = 0; i < 4; ++i) {
    auto& ring = lens.ring("Airy Ring", amounts[i], 1, radii[i], 9, rgb(255, 235, 215));
    ring.chromatic_spread = .35;
    ring.ring_side_falloff = 0;
    ring.edge_wobble = .12;
    ring.streaks = .15;
  }
  return look;
}

// A diffraction star filter from the seventies: eight points that break into a spectrum
// towards their tips.
LensFlareLookValues star_filter(StableIds& ids) {
  LensFlareLookValues look{macros(1.05, 1, 0, .5, 1), {}};
  LensKit lens(look, &ids, 349);
  lens.surface_mix(.4, .3, .1, .3, .3);
  lens.bloom("Core", 1, 11, 220, .38, 2.2, rgb(255, 244, 228));
  lens.veil("Veil", .12, 680, rgb(255, 225, 190));
  auto& star = lens.spikes("Star", 2.2, 4, 680, 5, rgb(255, 255, 255), 22);
  star.variation = .3;
  // Diffraction bends blue least, so blue sits nearest the core and red at the tips.
  star.rainbow = -.75;
  star.inner_radius = 40;
  star.ray_softness = .55;
  star.taper = .5;
  lens.ghost("Ghost", .05, -.6, 64, rgb(225, 215, 195));
  return look;
}

// An old single-coated lens: few, bright, warm reflections that keep the highlights' own
// colour, rounded six-blade shapes and a warm veil.
LensFlareLookValues uncoated_glass(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 0, 1, 1), {}};
  LensKit lens(look, &ids, 419);
  auto& glass = lens.image_ghost("Uncoated", 1);
  glass.count = 4;
  glass.bounces = 2;
  glass.bounce_energy = .7;
  glass.ghost_blur = 24;
  glass.blades = 6;
  glass.roundness = .8;
  glass.edge = .3;
  glass.fill = .7;
  glass.veil = .3;
  glass.curvature = .4;
  glass.chromatic_spread = .08;
  glass.ghost_threshold = .5;
  glass.source_color = .9;
  glass.seed = 11;
  lens.ramp(glass, {{0, rgb(255, 190, 120)}, {.5, rgb(255, 150, 170)}, {1, rgb(240, 220, 150)}});
  return look;
}
} // namespace

void append_vintage_presets(std::vector<LensFlarePreset>& library) {
  append_preset_entries(library, "Vintage",
                        {
                            {"pinhole_airy", "Pinhole", {"pinhole", "rings", "soft"}, pinhole_airy},
                            {"uncoated_glass", "Uncoated Glass", {"reflections", "image", "warm"}, uncoated_glass},
                            {"star_filter", "Star Filter", {"filter", "star", "rainbow"}, star_filter},
                        });
}
} // namespace vecto::core::lens_flare_build
