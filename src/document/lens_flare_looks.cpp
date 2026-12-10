#include "vecto/core/lens_flare.hpp"
#include "lens_flare_lens_kit.hpp"

#include <utility>

// Built-in starter looks for the Lens Flare preset chip. Lengths are tuned for a
// 1920x1080 artboard; the Size macro scales them for other formats.
namespace vecto::core {
namespace {
using namespace lens_flare_build;

// A modern multi-coated prime: the light blooms, a faint veil, few weak ghosts.
LensFlareLookValues clean_spherical() {
  LensFlareLookValues look{macros(1, 1, 0, 1, 1), {}};
  LensKit lens(look, nullptr, 3);
  lens.bloom("Core Glow", 1, 13, 250, .3, 2.2, rgb(255, 244, 228));
  lens.veil("Veil", .22, 900, rgb(255, 214, 176));
  lens.ghosts("Near Ghosts", .17, 3, .62, .3, 7, 20, {{0, rgb(255, 214, 150)}, {1, rgb(150, 226, 190)}});
  lens.ghost("Main Ghost", .13, -.38, 64, rgb(170, 214, 200));
  lens.ghost("Spot", .3, -.55, 10, rgb(255, 196, 140));
  lens.ghosts("Far Ghosts", .1, 2, -1.02, -1.34, 118, 58, {{0, rgb(190, 170, 220)}, {1, rgb(240, 190, 150)}});
  return look;
}

// A night anamorphic: long soft blue line, oval ghosts, a smudged front element.
LensFlareLookValues anamorphic_night() {
  LensFlareLookValues look{macros(1.1, 1, 1, 1, 1.2), {}};
  LensKit lens(look, nullptr, 4);
  lens.surface_mix(.7, .45, .1, .3, .45);
  lens.bloom("Core", 1, 9, 180, .38, 2.4, rgb(190, 212, 255));
  lens.veil("Veil", .16, 760, rgb(110, 150, 255), 2.4);
  auto& main = lens.line("Anamorphic Streak", 1.15, 1700, 3, rgb(255, 255, 255));
  lens.ramp(main, {{0, rgb(190, 215, 255)}, {.35, rgb(110, 165, 255)}, {1, rgb(70, 110, 240)}});
  lens.line("Hairline Streak", .3, 2500, 1, rgb(165, 200, 255));
  lens.ghosts("Blue Ghosts", .15, 3, .36, -.12, 26, 62, {{0, rgb(120, 170, 255)}, {1, rgb(130, 220, 240)}});
  lens.ghost("Big Ghost", .08, -.82, 128, rgb(170, 150, 255));
  lens.ghost("Small Ghost", .18, -1.15, 30, rgb(120, 200, 255));
  lens.dirt("Lens Dirt", .55, 1.5, rgb(190, 212, 255));
  return look;
}

// A low sun through a dusty wide angle: heavy veil, warm hexes, dirt lit up. Hot air boils
// the whole light a few times a second and churns around it, while dust blows through. The
// hexes and dirt are on the glass, so they only follow the light. A starter look must render
// exactly as its preset does, so it cannot use element Shimmer, whose timing follows the
// element id: these clocks do not.
LensFlareLookValues desert_sun() {
  LensFlareLookValues look{macros(1.25, 1.35, 0, 1, .8), {}};
  LensKit lens(look, nullptr, 9);
  lens.aperture(6, .35, 12);
  lens.surface_mix(.5, .3, .25, .1, .35);
  lens.flicker(.14, 5);
  lens.bloom("Sun", 1.4, 34, 500, .42, 1.8, rgb(255, 222, 170));
  auto& haze = lens.veil("Haze", .34, 1200, rgb(255, 172, 96));
  haze.dirt_influence = .55;
  auto& rays = lens.burst("Sun Rays", .14, 70, 480, 1.6, rgb(255, 220, 170));
  rays.inner_radius = 30;
  auto& heat = lens.shimmer("Heat", .2, 60, 260, rgb(255, 205, 150));
  heat.speed = 6;
  auto& dust = lens.fan("Blowing Dust", .08, 1300, 360, rgb(255, 176, 100));
  dust.rainbow = 0;
  dust.taper = .7;
  dust.inner_radius = 0;
  dust.fog = .7;
  dust.fog_scale = 420;
  dust.fog_drift = 18;
  lens.arc("Sun Arc", .1, 560, 58, 46, rgb(255, 200, 150));
  lens.ghost("Small Hex", .22, .32, 20, rgb(255, 190, 110));
  lens.ghosts("Hex Ghosts", .13, 2, -.2, -.5, 54, 88, {{0, rgb(255, 170, 90)}, {1, rgb(230, 120, 70)}});
  lens.ghost("Far Hex", .07, -1.24, 150, rgb(190, 110, 80));
  lens.dirt("Lens Dirt", .34, 1, rgb(255, 226, 190));
  return look;
}

// An exaggerated cine-sci-fi flare: a very long streak, cross and scattered ghosts.
LensFlareLookValues hyperdrive() {
  LensFlareLookValues look{macros(1.35, 1.15, .6, 1.3, 1.3), {}};
  LensKit lens(look, nullptr, 13);
  lens.aperture(8, .5, 20);
  // The drive surges slowly and its spray drifts past the glass. No element Shimmer: this is a
  // starter look, which must render pixel-equal to its preset.
  lens.flicker(.5, 1.1);
  lens.bloom("Core", 1, 17, 300, .34, 2, rgb(205, 225, 255));
  lens.veil("Veil", .16, 900, rgb(110, 150, 255), 2);
  auto& main = lens.line("Main Streak", 1.3, 2400, 4, rgb(255, 255, 255));
  lens.ramp(main, {{0, rgb(205, 225, 255)}, {.4, rgb(90, 150, 255)}, {1, rgb(120, 90, 255)}});
  lens.line("Cross", .3, 520, 2, rgb(200, 220, 255), 90).stretch = 0;
  lens.spikes("Diagonals", .16, 2, 420, 1.5, rgb(220, 230, 255), 45);
  lens.ghosts("Big Ghosts", .11, 3, .7, .1, 90, 40, {{0, rgb(120, 180, 255)}, {1, rgb(130, 240, 210)}});
  lens.ghost("Far Ghost", .08, -1.3, 190, rgb(230, 130, 220));
  auto& spray = lens.orbs("Ghost Spray", .32, 16, 5, 22, 713, rgb(190, 215, 255));
  spray.axis = -.9;
  spray.drift = 45;
  return look;
}

// A small specular highlight: a small uneven cross, almost nothing else.
LensFlareLookValues subtle_glint() {
  LensFlareLookValues look{macros(.85, .6, 0, .5, 1), {}};
  LensKit lens(look, nullptr, 2);
  lens.bloom("Glint", 1, 7, 130, .6, 2.2, rgb(255, 248, 238));
  lens.line("Horizontal", 5, 460, 2.4, rgb(255, 244, 230), 4).stretch = 0;
  lens.line("Vertical", 3.2, 300, 2, rgb(255, 244, 230), 94).stretch = 0;
  lens.ghost("Faint Ghost", .1, -.35, 26, rgb(190, 225, 240));
  return look;
}

// A stopped-down lens: diffraction spikes over many uneven fine rays.
LensFlareLookValues star_burst() {
  LensFlareLookValues look{macros(1.2, 1, 0, 1, 1), {}};
  LensKit lens(look, nullptr, 21);
  lens.aperture(7, .85, 14);
  lens.bloom("Core", 1.2, 17, 340, .38, 2, rgb(255, 242, 226));
  lens.burst("Starburst", .7, 130, 560, 1.1, rgb(255, 236, 214));
  lens.ghost("Iris", .14, -.42, 46, rgb(170, 210, 240));
  lens.ghosts("Ghosts", .12, 2, -.86, -1.34, 26, 66, {{0, rgb(170, 225, 230)}, {1, rgb(250, 190, 150)}});
  lens.arc("Hoop", .03, 620, 34, 30, rgb(255, 220, 200));
  return look;
}

// Light breaking on ice or cut glass: a fine glint, twinkling points, faint shimmer.
LensFlareLookValues crystal_sparkle() {
  LensFlareLookValues look{macros(1, .9, 0, .8, 1), {}};
  LensKit lens(look, nullptr, 7);
  lens.aperture(6, .3, 8);
  lens.bloom("Core", 1, 8, 190, .42, 2.2, rgb(235, 245, 255));
  lens.glint("Glint", .9, 4, 280, 1.5, rgb(240, 248, 255), 12);
  lens.spikes("Rays", .22, 3, 360, 1, rgb(215, 232, 255), 34);
  lens.sparkle("Sparkle", .55, 14, 170, 26, rgb(235, 245, 255));
  lens.shimmer("Shimmer", .2, 60, 300, rgb(220, 236, 255));
  lens.ghost("Ghost", .1, -.42, 44, rgb(190, 220, 255));
  return look;
}

// An old uncoated prime: strong warm veil, caustics, muddy ghosts of unequal size.
LensFlareLookValues vintage_prime() {
  LensFlareLookValues look{macros(1.1, 1.1, 0, 1.2, 1.1), {}};
  LensKit lens(look, nullptr, 17);
  lens.aperture(9, .7, 18);
  lens.surface_mix(.5, .4, .2, .15, .3);
  lens.bloom("Core", 1.1, 23, 400, .38, 1.9, rgb(255, 226, 186));
  lens.veil("Haze", .38, 1200, rgb(255, 180, 120));
  lens.caustic("Caustic", .028, -.72, 120, 2, .3, rgb(255, 200, 140));
  lens.arc("Hoop", .07, 480, 46, 40, rgb(255, 200, 160));
  lens.ghosts("Near Ghosts", .17, 3, .42, .1, 34, 14, {{0, rgb(255, 196, 120)}, {1, rgb(170, 225, 170)}});
  lens.ghost("Green Ghost", .12, -.34, 74, rgb(150, 220, 175));
  lens.ghost("Far Ghost", .08, -1.2, 124, rgb(190, 170, 225));
  lens.dirt("Lens Dirt", .2, 1, rgb(255, 228, 196));
  return look;
}
} // namespace

LensFlareLookValues lens_flare_look(LensFlareLook look) {
  switch (look) {
    case LensFlareLook::clean_spherical: return clean_spherical();
    case LensFlareLook::anamorphic_night: return anamorphic_night();
    case LensFlareLook::desert_sun: return desert_sun();
    case LensFlareLook::hyperdrive: return hyperdrive();
    case LensFlareLook::subtle_glint: return subtle_glint();
    case LensFlareLook::star_burst: return star_burst();
    case LensFlareLook::crystal_sparkle: return crystal_sparkle();
    case LensFlareLook::vintage_prime: return vintage_prime();
  }
  return clean_spherical();
}
} // namespace vecto::core