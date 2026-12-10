#include "lens_flare_preset_library_catalog.hpp"

namespace vecto::core::lens_flare_build {
namespace {
// A phone: one tiny green dot exactly opposite the light, and a greasy smear from a
// thumb on the glass.
LensFlareLookValues phone_camera(StableIds& ids) {
  LensFlareLookValues look{macros(1.05, .9, 0, 1, .7), {}};
  LensKit lens(look, &ids, 331);
  lens.surface_mix(.2, .8, 0, .05, .35);
  lens.bloom("Core", 1, 9, 170, .44, 2.2, rgb(240, 246, 255));
  lens.veil("Veil", .2, 520, rgb(205, 220, 240));
  auto& smear = lens.line("Thumb Smear", .8, 520, 9, rgb(235, 240, 255), 62);
  smear.ray_softness = 1;
  smear.asymmetry = .4;
  auto& dot = lens.ghost("Green Dot", 1.2, -1, 10, rgb(120, 255, 190));
  dot.fill = .75;
  dot.softness = .25;
  dot.clip = 0;
  lens.ghost("Dot Halo", .1, -.96, 34, rgb(90, 210, 170));
  lens.dirt("Grease", .22, 1.3, rgb(235, 240, 250));
  return look;
}

// An arc welder: a violent blue-white core that will not hold still, a torn corona, and
// orange spatter that has nothing to do with the arc's colour. The whole arc jumps together,
// but the spatter comes in irregular bursts, and the ionised air churns behind it.
LensFlareLookValues welding_arc(StableIds& ids) {
  LensFlareLookValues look{macros(1.4, 1, 0, .5, 1.2), {}};
  LensKit lens(look, &ids, 337);
  lens.flicker(.28, 24, LensFlareFlickerStyle::twitchy);
  lens.bloom("Arc", 1.5, 16, 260, .5, 2, rgb(225, 240, 255));
  auto& air = lens.veil("Ionised Air", .26, 640, rgb(90, 170, 255));
  air.shimmer = .3;
  air.shimmer_speed = 5;
  auto& corona = lens.shimmer("Torn Corona", .9, 120, 300, rgb(170, 220, 255));
  corona.complexity = .9;
  corona.speed = 8;
  auto& spatter = lens.burst("Spatter", 1.8, 44, 560, 1.2, rgb(255, 255, 255));
  spatter.use_aperture = false;
  spatter.blades = 0;
  spatter.variation = 1;
  spatter.inner_radius = 170;
  spatter.inner_softness = 90;
  spatter.ray_softness = .2;
  spatter.shimmer = .85;
  spatter.shimmer_speed = 11;
  lens.ramp(spatter, {{0, rgb(255, 225, 170)}, {.5, rgb(255, 150, 70)}, {1, rgb(220, 70, 30)}});
  lens.ghost("Ghost", .06, -.5, 60, rgb(140, 190, 255));
  return look;
}

// Condensation on the front glass: the picture sinks into a milky wash and the light has
// no edges at all. The film slowly thins and returns as the glass warms and cools, while the
// light behind it holds nearly steady.
LensFlareLookValues fogged_lens(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1.1, 0, .2, .3), {}};
  LensKit lens(look, &ids, 341);
  lens.surface_mix(.1, .5, 0, 0, .45);
  auto& core = lens.bloom("Core", .8, 30, 460, .7, 1.9, rgb(245, 248, 255));
  core.shimmer = .2;
  core.shimmer_speed = .15;
  auto& fog = lens.veil("Fog", .6, 1100, rgb(225, 232, 240));
  fog.shimmer = .9;
  fog.shimmer_speed = .25;
  auto& wet = lens.dirt("Condensation", .1, .9, rgb(235, 240, 248));
  wet.veil = .6;
  wet.shimmer = .85;
  wet.shimmer_speed = .19;
  return look;
}

// A greasy filter: the glow is dragged one way along the smear and barely spreads the other.
LensFlareLookValues greasy_filter(StableIds& ids) {
  LensFlareLookValues look{macros(1.05, 1, 0, .3, .4), {}};
  LensKit lens(look, &ids, 347);
  lens.surface_mix(0, 1, .1, 0, .5);
  lens.bloom("Core", 1, 14, 220, .45, 2.2, rgb(255, 246, 232));
  lens.veil("Smear", .36, 520, rgb(255, 232, 205), 3.2, 24);
  lens.veil("Second Wipe", .14, 380, rgb(240, 225, 215), 2.4, 31);
  auto& drag = lens.line("Drag", .5, 1100, 22, rgb(255, 240, 220), 24);
  drag.ray_softness = 1;
  drag.asymmetry = .35;
  return look;
}

// A fluorescent tube: a long even bar, not a point, with the same bar blurred into the room.
// Its gas never holds still: a fast electrical hum with small stutters, the glare trembling
// a little behind it.
LensFlareLookValues fluorescent_tube(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 0, .1, .2), {}};
  LensKit lens(look, &ids, 353);
  lens.flicker(.16, 14, LensFlareFlickerStyle::twitchy);
  auto& core = lens.bloom("Core", .5, 8, 170, .4, 2.4, rgb(235, 255, 242));
  core.shimmer = .25;
  core.shimmer_speed = 19;
  auto& tube = lens.line("Tube", 2, 980, 20, rgb(235, 255, 242));
  tube.ray_softness = .1;
  tube.taper = 0;
  tube.glow_width = 1.5;
  tube.asymmetry = 0;
  tube.length_growth = 0;
  tube.shimmer = .18;
  tube.shimmer_speed = 23;
  auto& glare = lens.line("Bar Glare", .6, 1500, 70, rgb(205, 240, 220));
  glare.ray_softness = 1;
  glare.glow_width = .6;
  glare.asymmetry = 0;
  glare.shimmer = .3;
  glare.shimmer_speed = 9;
  auto& room = lens.veil("Room", .16, 760, rgb(205, 235, 220), 2.4);
  room.shimmer = .12;
  room.shimmer_speed = 5;
  return look;
}

// A bare tungsten bulb: a small orange-white filament glow that hardly reaches the room.
// The hot filament cannot flicker fast, so the light only sways, while warm air rises
// around it and the glass catches it.
LensFlareLookValues tungsten_bulb(StableIds& ids) {
  LensFlareLookValues look{macros(1.1, 1, 0, .4, .6), {}};
  LensKit lens(look, &ids, 359);
  lens.flicker(.07, 1.1);
  lens.bloom("Filament", 1.5, 12, 220, .5, 2.3, rgb(255, 190, 110));
  auto& air = lens.veil("Warm Air", .18, 520, rgb(255, 150, 70));
  air.shimmer = .3;
  air.shimmer_speed = .7;
  auto& heat = lens.shimmer("Heat", .14, 44, 190, rgb(255, 176, 100));
  heat.speed = 2.2;
  auto& glint = lens.glint("Filament Glint", .5, 4, 120, 1.6, rgb(255, 210, 150));
  glint.shimmer = .55;
  glint.shimmer_speed = 3.5;
  auto& glass = lens.ring("Glass Halo", .03, 1, 130, 16, rgb(255, 190, 120));
  glass.ring_side_falloff = .3;
  glass.shimmer = .35;
  glass.shimmer_speed = 1.3;
  lens.ghost("Ghost", .06, -.6, 44, rgb(255, 180, 110));
  return look;
}

// A camera flash in the frame: a cold burst with a hard edge of falloff and a wash of bounce.
LensFlareLookValues camera_flash(StableIds& ids) {
  LensFlareLookValues look{macros(1.5, 1, 0, .35, .8), {}};
  LensKit lens(look, &ids, 367);
  lens.aperture(6, .5);
  lens.bloom("Flash", 1.5, 20, 420, .6, 2.5, rgb(235, 244, 255));
  lens.veil("Bounce", .24, 980, rgb(210, 225, 255));
  lens.burst("Shutter Spikes", .14, 8, 420, 2.4, rgb(230, 240, 255));
  lens.ghost("Ghost", .1, -.4, 90, rgb(170, 200, 255));
  return look;
}

// A neon sign in wet air: the colour itself glows, and the air around it takes the colour.
// The gas buzzes fast with little dropouts, while the wet air rolls slowly through the glow.
LensFlareLookValues neon_haze(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 0, 0, 0), {}};
  look.look.fog_evolution = .16;
  LensKit lens(look, &ids, 379);
  lens.flicker(.14, 17, LensFlareFlickerStyle::twitchy);
  auto& core = lens.bloom("Tube", 1.1, 22, 420, .75, 1.9, rgb(255, 40, 130));
  core.shimmer = .12;
  core.shimmer_speed = 7;
  auto& pink = lens.veil("Pink Air", .3, 800, rgb(255, 30, 120));
  pink.shimmer = .18;
  pink.shimmer_speed = .6;
  auto& tube = lens.line("Tube Glow", .7, 360, 14, rgb(255, 70, 150), -12);
  tube.ray_softness = .6;
  tube.shimmer = .28;
  tube.shimmer_speed = 21;
  auto& wet = lens.fan("Wet Air", .16, 1500, 360, rgb(255, 70, 150));
  wet.rainbow = 0;
  wet.taper = .7;
  wet.inner_radius = 0;
  wet.fog = .7;
  wet.fog_scale = 420;
  wet.fog_drift = 12;
  return look;
}
} // namespace

void append_practical_presets(std::vector<LensFlarePreset>& library) {
  append_preset_entries(library, "Practical",
                        {
                            {"phone_camera", "Phone Camera", {"phone", "green", "smudge"}, phone_camera},
                            {"welding_arc", "Welding Arc", {"arc", "sparks", "flicker"}, welding_arc},
                            {"fogged_lens", "Fogged Lens", {"condensation", "haze", "soft"}, fogged_lens},
                            {"greasy_filter", "Greasy Filter", {"smear", "filter", "soft"}, greasy_filter},
                            {"fluorescent_tube", "Fluorescent Tube", {"tube", "bar", "interior"}, fluorescent_tube},
                            {"tungsten_bulb", "Tungsten Bulb", {"bulb", "warm", "interior"}, tungsten_bulb},
                            {"camera_flash", "Camera Flash", {"flash", "cold", "burst"}, camera_flash},
                            {"neon_haze", "Neon in Haze", {"neon", "pink", "night"}, neon_haze},
                        });
}
} // namespace vecto::core::lens_flare_build
