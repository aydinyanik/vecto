#include "lens_flare_preset_library_catalog.hpp"

namespace vecto::core::lens_flare_build {
namespace {
// A light just inside the shade: the blacks lift and the whole image goes milky, with
// one huge shape barely there.
LensFlareLookValues veiling_glare(StableIds& ids) {
  LensFlareLookValues look{macros(1.1, 1.1, 0, .7, .7), {}};
  LensKit lens(look, &ids, 311);
  lens.surface_mix(.3, .3, .1, .05, .25);
  lens.bloom("Core", .9, 16, 420, .46, 1.7, rgb(255, 244, 230));
  lens.veil("Glare", .5, 1100, rgb(235, 225, 215)).dirt_influence = .08;
  lens.veil("Lift", .2, 1500, rgb(170, 180, 190)).dirt_influence = 0;
  lens.ghost("Huge Ghost", .03, -.35, 300, rgb(215, 215, 200));
  lens.dirt("Grease", .08, 1, rgb(250, 240, 228));
  return look;
}
// The frame's own highlights echoing between the lens elements, with no light of its own.
LensFlareLookValues lens_reflections(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 0, 1, 1), {}};
  LensKit lens(look, &ids, 307);
  lens.image_ghost("Reflections", .8);
  return look;
}

// The same highlights bouncing between the elements again and again: four bounces that keep
// most of their light, each a little smaller, softer and further along the coating's colours.
LensFlareLookValues deep_echoes(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 0, 1, 1), {}};
  LensKit lens(look, &ids, 401);
  auto& echoes = lens.image_ghost("Echoes", .7);
  echoes.count = 4;
  echoes.bounces = 4;
  echoes.bounce_scale = -.92;
  echoes.bounce_energy = .72;
  echoes.ghost_blur = 10;
  echoes.edge = .45;
  echoes.fill = .5;
  echoes.curvature = .5;
  echoes.variation = .8;
  echoes.seed = 3;
  return look;
}

// A greasy, milky front element: wide soft reflections, a strong veil and the lens surface
// mottling them, so every highlight leaves a haze.
LensFlareLookValues hazy_glass(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 0, 1, 1), {}};
  LensKit lens(look, &ids, 409);
  auto& haze = lens.image_ghost("Haze", .9);
  haze.count = 4;
  haze.bounces = 2;
  haze.ghost_blur = 60;
  haze.veil = .5;
  haze.ghost_threshold = .45;
  haze.dirt_influence = .5;
  haze.blades = 0;
  haze.edge = .35;
  haze.fill = .7;
  lens.ramp(haze, {{0, rgb(255, 235, 215)}, {1, rgb(215, 230, 255)}});
  return look;
}
} // namespace

void append_cinematic_presets(std::vector<LensFlarePreset>& library) {
  append_preset_entries(library, "Cinematic",
                        {
                            {"veiling_glare", "Veiling Glare", {"glare", "milky", "soft"}, veiling_glare},
                            {"lens_reflections", "Lens Reflections", {"reflections", "image", "ghosts"}, lens_reflections},
                            {"deep_echoes", "Deep Echoes", {"reflections", "image", "bounces"}, deep_echoes},
                            {"hazy_glass", "Hazy Glass", {"reflections", "image", "haze"}, hazy_glass},
                        });
}
} // namespace vecto::core::lens_flare_build
