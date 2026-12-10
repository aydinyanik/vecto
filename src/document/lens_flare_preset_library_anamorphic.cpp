#include "lens_flare_preset_library_catalog.hpp"

namespace vecto::core::lens_flare_build {
namespace {
// An old anamorphic with rose coatings: a short fat smear instead of a needle.
LensFlareLookValues rose_cylinder(StableIds& ids) {
  LensFlareLookValues look{macros(1.05, 1, .9, 1.1, 1), {}};
  LensKit lens(look, &ids, 307);
  lens.surface_mix(.4, .5, .1, .1, .3);
  lens.bloom("Core", 1, 10, 180, .34, 2.4, rgb(255, 232, 236));
  lens.veil("Veil", .06, 520, rgb(230, 90, 130), 2.6);
  auto& bar = lens.line("Soft Bar", 1, 2200, 9, rgb(255, 255, 255));
  lens.ramp(bar, {{0, rgb(255, 220, 228)}, {.45, rgb(245, 120, 160)}, {1, rgb(170, 60, 130)}});
  bar.taper = .15;
  bar.ray_softness = .8;
  bar.glow_width = 4;
  bar.break_up = .35;
  bar.break_size = 150;
  bar.break_spread = 14;
  bar.break_growth = .8;
  bar.break_slide = .3;
  bar.dirt_influence = .3;
  auto& thread = lens.line("Thread", .7, 2400, 2.2, rgb(240, 150, 180));
  thread.taper = .15;
  thread.follow = .75;
  thread.break_up = .5;
  thread.break_size = 210;
  thread.break_spread = 16;
  thread.break_growth = .5;
  thread.break_slide = .3;
  lens.ghost("Near Oval", .12, .36, 30, rgb(245, 160, 190));
  lens.ghost("Wide Oval", .08, -.22, 84, rgb(230, 150, 200));
  lens.ghost("Amber Oval", .1, -.78, 26, rgb(240, 180, 130));
  lens.ghost("Far Oval", .06, -1.26, 120, rgb(190, 140, 215));
  lens.dirt("Lens Dirt", .18, 1, rgb(255, 215, 225));
  return look;
}

// A long deep blue line that is not one line: nearly whole on a small light, it opens into
// separate pieces as Size grows, some on a rail of their own, with brighter teal fragments
// on it and a compact white core fringed by short rose rays. Animate Size as the camera
// nears.
LensFlareLookValues broken_blue(StableIds& ids) {
  LensFlareLookValues look{macros(1.15, 1, .15, .9, .7), {}};
  LensKit lens(look, &ids, 379);
  lens.surface_mix(.5, .4, .05, .08, .35);
  lens.bloom("Core", 1.5, 19, 320, .16, 3, rgb(255, 250, 247));
  auto& fringe = lens.bloom("Rose Fringe", .35, 0, 130, 1.1, 2.6, rgb(255, 255, 255));
  fringe.inner_radius = 34;
  fringe.inner_softness = 34;
  lens.ramp(fringe, {{0, rgb(255, 205, 185)}, {.5, rgb(235, 110, 135)}, {1, rgb(80, 40, 150)}});
  auto& rays = lens.burst("Rose Rays", .9, 46, 170, .9, rgb(255, 165, 160));
  rays.use_aperture = false;
  rays.blades = 0;
  rays.variation = 1;
  rays.ray_softness = .2;
  lens.veil("Blue Air", .05, 520, rgb(20, 60, 220), 3);
  auto& main = lens.line("Blue Streak", 1.25, 3000, 8, rgb(255, 255, 255));
  lens.ramp(main, {{0, rgb(70, 140, 255)}, {.3, rgb(14, 60, 240)}, {1, rgb(8, 34, 190)}});
  main.taper = .1;
  main.ray_softness = .5;
  main.glow_width = 3;
  main.break_up = .32;
  main.break_size = 190;
  main.break_spread = 20;
  main.break_growth = .9;
  main.break_slide = .3;
  main.dirt_influence = .3;
  auto& rail = lens.line("Second Rail", .7, 2800, 5, rgb(20, 75, 240));
  rail.taper = .1;
  rail.follow = .85;
  rail.ray_softness = .5;
  rail.break_up = .4;
  rail.break_size = 260;
  rail.break_spread = 12;
  rail.break_growth = .9;
  rail.break_slide = .3;
  auto& teal = lens.line("Teal Fragments", 1, 2800, 7, rgb(40, 165, 240));
  teal.taper = .1;
  teal.ray_softness = .4;
  teal.inner_radius = 140;
  teal.inner_softness = 70;
  teal.break_up = .42;
  teal.break_size = 120;
  teal.break_growth = .7;
  teal.break_slide = .3;
  auto& pale = lens.line("Pale Piece", .9, 3000, 3.4, rgb(175, 190, 255));
  pale.taper = .1;
  pale.follow = .6;
  pale.inner_radius = 520;
  pale.inner_softness = 200;
  pale.break_up = .45;
  pale.break_size = 340;
  pale.break_growth = .8;
  lens.ghost("Wide Ghost", .04, -.5, 110, rgb(40, 90, 230));
  lens.dirt("Lens Dirt", .07, 1, rgb(170, 195, 255));
  return look;
}

// Reflections through anamorphic glass: the round aperture squeezed into tall ovals and a
// blue-violet coating, as cylindrical lenses render out-of-focus light.
LensFlareLookValues anamorphic_glass(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 1, 1, 1), {}};
  LensKit lens(look, &ids, 431);
  auto& glass = lens.image_ghost("Anamorphic", .85);
  glass.count = 4;
  glass.bounces = 2;
  glass.ghost_blur = 20;
  glass.blades = 0;
  lens.ramp(glass, {{0, rgb(120, 170, 255)}, {.5, rgb(90, 140, 255)}, {1, rgb(170, 120, 255)}});
  return look;
}
} // namespace

void append_anamorphic_presets(std::vector<LensFlarePreset>& library) {
  append_preset_entries(library, "Anamorphic",
                        {
                            {"rose_cylinder", "Rose Cylinder", {"anamorphic", "rose", "soft"}, rose_cylinder},
                            {"broken_blue", "Broken Blue", {"anamorphic", "blue", "broken"}, broken_blue},
                            {"anamorphic_glass", "Anamorphic Glass", {"reflections", "image", "anamorphic", "blue"}, anamorphic_glass},
                        });
}
} // namespace vecto::core::lens_flare_build
