#include "vecto/core/lens_flare_presets.hpp"
#include "lens_flare_lens_kit.hpp"
#include "lens_flare_preset_library_catalog.hpp"
#include "lens_flare_preset_library_elements.hpp"
#include "lens_flare_preset_library_textured.hpp"

#include <utility>

// The built-in Lens Flare preset library (LF-3): the eight starter looks (their IDs
// and names unchanged) and the seed presets, three per gallery category. Lengths are
// tuned for a 1920x1080 artboard like the starter looks.
namespace vecto::core {
namespace {
using namespace lens_flare_build;

struct Seed final {
  std::string_view id, name, category;
  std::vector<std::string> tags;
  LensFlareLookValues look;
  std::vector<LensFlareGroup> groups{};
};

// Anamorphic ---------------------------------------------------------------------

// Tungsten through an anamorphic: an amber line going red at its tips, oval warm ghosts.
LensFlareLookValues amber_anamorphic() {
  LensFlareLookValues look{macros(1.1, 1, 1, 1, 1.1), {}};
  LensKit lens(look, nullptr, 41);
  lens.surface_mix(.5, .4, .1, .2, .35);
  lens.bloom("Core", 1, 10, 190, .38, 2.3, rgb(255, 226, 186));
  lens.veil("Veil", .16, 720, rgb(255, 150, 80), 2.4);
  auto& main = lens.line("Amber Streak", 1.15, 1500, 3, rgb(255, 255, 255));
  lens.ramp(main, {{0, rgb(255, 214, 160)}, {.4, rgb(255, 150, 70)}, {1, rgb(220, 70, 40)}});
  main.break_up = .24;
  main.break_size = 230;
  main.break_spread = 7;
  main.break_growth = .8;
  main.break_slide = .3;
  auto& hairline = lens.line("Hairline", .25, 2300, 1, rgb(255, 180, 120));
  hairline.follow = .85;
  hairline.break_up = .4;
  hairline.break_size = 320;
  hairline.break_spread = 10;
  hairline.break_growth = .7;
  hairline.break_slide = .3;
  lens.ghosts("Near Ghosts", .15, 3, .44, -.04, 22, 58, {{0, rgb(255, 180, 110)}, {1, rgb(240, 130, 110)}});
  lens.ghost("Big Ghost", .07, -.86, 118, rgb(230, 130, 90));
  lens.ghost("Teal Spot", .16, -1.18, 26, rgb(110, 200, 190));
  lens.dirt("Lens Dirt", .3, 1.2, rgb(255, 214, 170));
  return look;
}

// A clean anamorphic with teal coatings: a shorter line and pill-shaped ghosts.
LensFlareLookValues teal_pill_anamorphic() {
  LensFlareLookValues look{macros(1.05, 1, 1, 1.2, 1.1), {}};
  LensKit lens(look, nullptr, 43);
  lens.bloom("Core", 1, 9, 170, .36, 2.4, rgb(226, 248, 244));
  lens.veil("Veil", .12, 620, rgb(90, 190, 180), 2.2);
  auto& main = lens.line("Teal Streak", .85, 1200, 2.4, rgb(255, 255, 255));
  lens.ramp(main, {{0, rgb(220, 250, 245)}, {.5, rgb(90, 210, 200)}, {1, rgb(50, 140, 170)}});
  // Clean coatings: a thin line in short pieces, opening further as the camera nears.
  main.break_up = .46;
  main.break_size = 140;
  main.break_spread = 6;
  main.break_growth = .5;
  main.break_slide = .3;
  lens.ghosts("Pills", .16, 2, .42, .16, 42, 26, {{0, rgb(110, 220, 200)}, {1, rgb(130, 200, 230)}});
  lens.ghost("Wide Pill", .1, -.3, 92, rgb(90, 200, 190));
  lens.ghost("Rose Pill", .12, -.74, 40, rgb(230, 150, 170));
  lens.ghost("Far Pill", .07, -1.22, 136, rgb(110, 180, 220));
  return look;
}

// Cinematic ----------------------------------------------------------------------

// A contemporary prime stopped down a little: faint polygons, very little veil.
LensFlareLookValues modern_prime() {
  LensFlareLookValues look{macros(1, 1, 0, 1, .9), {}};
  LensKit lens(look, nullptr, 47);
  lens.aperture(9, .55, 22);
  lens.bloom("Core", 1, 12, 230, .32, 2.3, rgb(255, 246, 234));
  lens.veil("Veil", .14, 720, rgb(235, 225, 215));
  lens.ghost("Spot", .24, .46, 9, rgb(255, 214, 170));
  lens.ghosts("Near Ghosts", .13, 2, .2, -.08, 32, 18, {{0, rgb(160, 220, 200)}, {1, rgb(180, 205, 240)}});
  lens.ghost("Main Ghost", .1, -.52, 84, rgb(165, 215, 195));
  lens.ghost("Far Ghost", .06, -1.28, 142, rgb(205, 180, 225));
  return look;
}

// The wide soft halo of a light just outside the frame: a big feathered arc and veil.
LensFlareLookValues wide_halo_cine() {
  LensFlareLookValues look{macros(1.1, 1.1, 0, .9, 1), {}};
  LensKit lens(look, nullptr, 53);
  lens.surface_mix(.35, .55, .4, .05, .35);
  lens.bloom("Core", 1, 18, 360, .4, 2, rgb(255, 232, 204));
  lens.veil("Veil", .34, 1000, rgb(255, 196, 150));
  lens.arc("Wide Arc", .065, 680, 72, 90, rgb(255, 214, 180));
  lens.ghost("Ghost", .1, -.48, 76, rgb(220, 190, 160));
  lens.ghost("Far Ghost", .06, -1.16, 160, rgb(170, 190, 220));
  lens.dirt("Lens Dirt", .26, 1.1, rgb(255, 230, 205));
  return look;
}

// Sun & Sky ----------------------------------------------------------------------

// A high, hard sun: white core, a fine ray crown, a thin wash of sky-blue veil.
LensFlareLookValues high_noon() {
  LensFlareLookValues look{macros(1.3, 1.2, 0, .8, .9), {}};
  LensKit lens(look, nullptr, 59);
  lens.aperture(8, .6, 10);
  lens.surface_mix(.45, .2, .1, .15, .3);
  lens.bloom("Sun", 1.5, 30, 440, .36, 1.9, rgb(255, 250, 238));
  lens.veil("Sky Veil", .22, 1050, rgb(205, 225, 255));
  lens.burst("Ray Crown", .3, 110, 520, 1.1, rgb(255, 246, 226));
  lens.arc("Arc", .05, 640, 40, 34, rgb(240, 235, 255));
  lens.ghost("Green Ghost", .12, -.3, 58, rgb(165, 225, 190));
  lens.ghosts("Far Ghosts", .08, 2, -.84, -1.2, 34, 92, {{0, rgb(190, 220, 240)}, {1, rgb(235, 200, 165)}});
  lens.dirt("Lens Dirt", .18, .9, rgb(255, 248, 235));
  return look;
}

// Practical ----------------------------------------------------------------------

// An LED headlight at night: cold core, short spikes, a little dirt on the glass.
LensFlareLookValues car_headlight() {
  LensFlareLookValues look{macros(1.1, 1, .15, .7, .9), {}};
  LensKit lens(look, nullptr, 61);
  lens.aperture(6, .5, 8);
  lens.surface_mix(.6, .45, .05, .15, .35);
  lens.bloom("Core", 1.15, 15, 270, .42, 2.1, rgb(232, 240, 255));
  lens.veil("Veil", .14, 620, rgb(185, 205, 255), 1.4);
  lens.burst("Star", .42, 54, 400, 1.4, rgb(232, 240, 255));
  lens.ghost("Ghost", .09, -.36, 38, rgb(170, 200, 255));
  lens.ghost("Far Ghost", .05, -1.08, 74, rgb(205, 200, 235));
  lens.dirt("Lens Dirt", .26, 1.1, rgb(205, 220, 255));
  return look;
}

// Sodium vapour: one narrow orange, hazy night air, a soft six-point star. A discharge, but
// a far steadier one than neon: only a faint hum on the light, while the haze drifts slowly.
LensFlareLookValues sodium_street_lamp() {
  LensFlareLookValues look{macros(1, 1, 0, .6, .5), {}};
  LensKit lens(look, nullptr, 67);
  lens.aperture(6, .5, 16);
  lens.flicker(.07, 17, LensFlareFlickerStyle::twitchy);
  lens.bloom("Lamp", 1, 13, 300, .5, 1.9, rgb(255, 176, 92));
  auto& air = lens.veil("Air Glow", .3, 760, rgb(255, 128, 50));
  air.shimmer = .5;
  air.shimmer_speed = .22;
  lens.spikes("Star", .7, 3, 480, 2.2, rgb(255, 170, 90), 16);
  lens.ghost("Ghost", .07, -.4, 40, rgb(240, 150, 80));
  lens.ghost("Far Ghost", .04, -1.1, 88, rgb(190, 110, 70));
  return look;
}

// A candle: an unsteady warm bloom and nearly nothing from the lens. The whole flame sways
// slowly with quick licks on top, the warm air lags behind it, and the glare tears fast.
LensFlareLookValues candle_glow() {
  LensFlareLookValues look{macros(.95, 1, 0, .4, .6), {}};
  LensKit lens(look, nullptr, 71);
  lens.flicker(.22, 2.2);
  auto& flame = lens.bloom("Flame", 1, 10, 340, .56, 1.7, rgb(255, 182, 104));
  flame.shimmer = .25;
  flame.shimmer_speed = 7;
  auto& air = lens.veil("Warm Air", .22, 560, rgb(255, 120, 48));
  air.shimmer = .4;
  air.shimmer_speed = .8;
  auto& glare = lens.line("Faint Glare", .25, 300, 2, rgb(255, 190, 120));
  glare.shimmer = .6;
  glare.shimmer_speed = 5;
  lens.ghost("Ghost", .05, -.36, 30, rgb(235, 150, 90));
  return look;
}

// Vintage ------------------------------------------------------------------------

// A seventies zoom: many elements, so busy coloured ghosts and a dull rainbow arc.
LensFlareLookValues seventies_zoom() {
  LensFlareLookValues look{macros(1.1, 1.05, 0, 1.25, 1.2), {}};
  LensKit lens(look, nullptr, 73);
  lens.aperture(6, .4, 24);
  lens.surface_mix(.45, .55, .15, .2, .4);
  lens.bloom("Core", 1.05, 21, 380, .4, 1.9, rgb(255, 226, 180));
  lens.veil("Haze", .32, 1000, rgb(255, 170, 110));
  auto& arc = lens.arc("Rainbow Arc", .06, 540, 52, 60, rgb(255, 225, 200));
  arc.chromatic_spread = .45;
  lens.ghosts("Warm Run", .16, 3, .58, .24, 11, 30, {{0, rgb(255, 170, 90)}, {1, rgb(220, 200, 90)}});
  lens.ghost("Green Ghost", .13, -.12, 66, rgb(130, 215, 130));
  lens.ghosts("Mid Run", .11, 3, -.5, -.8, 34, 20, {{0, rgb(235, 110, 170)}, {1, rgb(110, 170, 225)}});
  lens.ghost("Big Ghost", .07, -1.3, 150, rgb(185, 150, 225));
  lens.dirt("Lens Dirt", .2, 1, rgb(255, 225, 190));
  return look;
}

// Reversal film through a cheap lens: faded warmth, gate flicker, dust. Each frame holds its
// own exposure at the camera's frame rate, the faded emulsion wavers more slowly, and the dust
// on the film changes from frame to frame.
LensFlareLookValues faded_super8() {
  LensFlareLookValues look{macros(1, 1.1, 0, .8, 1.1), {}};
  LensKit lens(look, nullptr, 79);
  lens.aperture(5, .5, 30);
  lens.flicker(.2, 18, LensFlareFlickerStyle::twitchy);
  lens.surface_mix(.8, .4, .05, .45, .5);
  lens.bloom("Core", 1, 20, 400, .44, 1.8, rgb(255, 214, 160));
  auto& fade = lens.veil("Fade", .4, 1100, rgb(255, 160, 96));
  fade.shimmer = .35;
  fade.shimmer_speed = 2.5;
  lens.ghost("Ghost", .13, -.26, 70, rgb(235, 170, 110));
  lens.ghost("Square Ghost", .1, -.86, 104, rgb(190, 175, 130));
  auto& dust = lens.dirt("Dust", .34, 1.1, rgb(255, 222, 180));
  dust.shimmer = .6;
  dust.shimmer_speed = 18;
  return look;
}

// Sci-Fi -------------------------------------------------------------------------

// A violet plasma drive: long violet line with a pink tip, a rough corona.
LensFlareLookValues warp_core() {
  LensFlareLookValues look{macros(1.2, 1.1, .7, 1.1, 1.4), {}};
  LensKit lens(look, nullptr, 83);
  lens.aperture(8, .5, 6);
  // The core breathes slowly, the torn line flutters fast, the corona churns between the two.
  lens.flicker(.4, .9);
  lens.bloom("Core", 1.1, 15, 280, .38, 2.1, rgb(232, 215, 255));
  lens.veil("Veil", .2, 760, rgb(150, 90, 255), 2.1);
  auto& main = lens.line("Violet Streak", 1.2, 2000, 3.4, rgb(255, 255, 255));
  lens.ramp(main, {{0, rgb(232, 215, 255)}, {.4, rgb(160, 100, 255)}, {1, rgb(235, 90, 200)}});
  // Unstable plasma: short torn pieces on rails of their own, already open at small sizes.
  main.break_up = .36;
  main.break_size = 150;
  main.break_spread = 14;
  main.break_growth = .45;
  main.break_slide = .4;
  main.break_edge = .35;
  main.shimmer = .85;
  main.shimmer_speed = 5;
  lens.shimmer("Corona", .32, 90, 300, rgb(195, 150, 255)).speed = 2.4;
  lens.ghosts("Near Ghosts", .12, 2, .38, .08, 44, 18, {{0, rgb(170, 120, 255)}, {1, rgb(120, 170, 255)}});
  lens.ghost("Ring Ghost", .1, -.44, 96, rgb(150, 110, 245)).fill = .06;
  lens.ghost("Far Ghost", .07, -1.24, 118, rgb(235, 100, 190));
  return look;
}

// A green energy discharge: uneven rays, a torn corona, faint ghosts.
LensFlareLookValues plasma_burst() {
  LensFlareLookValues look{macros(1.25, 1, 0, 1, 1.2), {}};
  LensKit lens(look, nullptr, 89);
  lens.aperture(7, .85, 18);
  // A churning discharge: hard dropouts, the arcs surge on their own, the corona boils.
  lens.flicker(.22, 12, LensFlareFlickerStyle::twitchy);
  lens.bloom("Core", 1.2, 15, 300, .4, 2.1, rgb(214, 255, 226));
  lens.veil("Veil", .18, 640, rgb(70, 225, 130));
  auto& burst = lens.burst("Burst", .5, 110, 460, 1.2, rgb(140, 255, 175));
  burst.shimmer = .75;
  burst.shimmer_speed = 3;
  lens.shimmer("Corona", .3, 70, 240, rgb(140, 255, 190)).speed = 3;
  lens.ghost("Ring Ghost", .1, -.4, 74, rgb(90, 225, 180)).fill = .06;
  lens.ghosts("Far Ghosts", .1, 2, -.8, -1.18, 22, 58, {{0, rgb(130, 235, 160)}, {1, rgb(95, 200, 215)}});
  return look;
}

// Stylized/Cel -------------------------------------------------------------------

// A drawn star: long thin points and flat coloured ghosts, the lines still tapering.
LensFlareLookValues anime_star() {
  LensFlareLookValues look{macros(1.15, 1, 0, 1, .8), {}};
  LensKit lens(look, nullptr, 97);
  lens.aperture(6, .1, 15);
  lens.bloom("Core", 1, 11, 170, .3, 2.6, rgb(255, 255, 250));
  auto& star = lens.glint("Star", 1.3, 4, 620, 2.4, rgb(255, 252, 240), 6);
  star.ray_softness = .15;
  auto& ring = lens.ghost("Ring", .3, -.26, 56, rgb(255, 214, 130));
  ring.fill = .03;
  ring.edge = .6;
  ring.softness = .25;
  auto& hex = lens.ghost("Hex", .24, -.58, 24, rgb(255, 170, 190));
  hex.fill = .55;
  hex.edge = .3;
  hex.softness = .22;
  auto& far = lens.ghost("Far Hex", .2, -.84, 34, rgb(150, 215, 240));
  far.fill = .55;
  far.edge = .3;
  far.softness = .22;
  return look;
}

// A printed comic burst: graphic rays of unequal length and width, one ring.
LensFlareLookValues comic_burst() {
  LensFlareLookValues look{macros(1.2, 1, 0, 1, .5), {}};
  LensKit lens(look, nullptr, 101);
  lens.bloom("Core", 1, 14, 200, .4, 2.4, rgb(255, 244, 190));
  auto& rays = lens.spikes("Rays", 2.2, 7, 720, 5, rgb(255, 214, 96), 11);
  rays.variation = .95;
  rays.thickness_jitter = 1.5;
  rays.ray_softness = .1;
  auto& fine = lens.spikes("Fine Rays", 1.4, 5, 420, 2.4, rgb(255, 232, 150), 27);
  fine.variation = .9;
  fine.ray_softness = .1;
  auto& ring = lens.ghost("Ring", .34, -.3, 66, rgb(255, 196, 90));
  ring.fill = .03;
  ring.edge = .6;
  ring.softness = .25;
  auto& dot = lens.ghost("Dot", .32, -.66, 20, rgb(240, 100, 130));
  dot.fill = .7;
  dot.softness = .2;
  return look;
}

// Subtle -------------------------------------------------------------------------

// Daylight through a window: only a soft bloom, a wash and one barely there ghost.
LensFlareLookValues soft_window() {
  LensFlareLookValues look{macros(.9, 1.2, 0, .5, .8), {}};
  LensKit lens(look, nullptr, 103);
  lens.bloom("Core", .85, 18, 380, .36, 1.9, rgb(255, 246, 232));
  lens.veil("Wash", .2, 900, rgb(255, 232, 210));
  lens.ghost("Ghost", .05, -.44, 66, rgb(210, 225, 215));
  return look;
}

// A specular point on metal or glass: a tiny cross leaning off the vertical.
LensFlareLookValues specular_kiss() {
  LensFlareLookValues look{macros(.9, .7, 0, .3, .8), {}};
  LensKit lens(look, nullptr, 107);
  lens.bloom("Core", 1, 6, 90, .5, 2.4, rgb(255, 252, 245));
  lens.glint("Kiss", .8, 4, 200, 1.5, rgb(255, 250, 240), 18);
  return look;
}

LensFlarePreset preset(Seed seed) {
  LensFlarePreset result;
  result.id = std::string(seed.id);
  result.name = std::string(seed.name);
  result.category = std::string(seed.category);
  result.tags = std::move(seed.tags);
  result.builtin = true;
  result.values.look = std::move(seed.look.look);
  result.values.elements = std::move(seed.look.elements);
  result.values.groups = std::move(seed.groups);
  return result;
}

std::vector<LensFlarePreset> build_library() {
  std::vector<LensFlarePreset> library;
  // The starter looks keep their IDs and names.
  constexpr std::array<std::string_view, 8> look_categories{
      "Cinematic", "Anamorphic", "Sun & Sky", "Sci-Fi", "Subtle", "Sun & Sky", "Stylized/Cel", "Vintage"};
  const std::array<std::vector<std::string>, 8> look_tags{{
      {"spherical", "clean", "ghosts"}, {"anamorphic", "blue", "streak", "night"}, {"sun", "warm", "dirt"},
      {"anamorphic", "streak", "blue", "space"}, {"glint", "small"}, {"starburst", "sun", "rays"},
      {"sparkle", "glint", "cool"}, {"vintage", "caustic", "warm"}}};
  for (std::size_t i = 0; i < lens_flare_look_names.size(); ++i) {
    auto values = lens_flare_look(LensFlareLook(i));
    library.push_back(preset({lens_flare_look_names[i], lens_flare_look_labels[i], look_categories[i], look_tags[i],
                              std::move(values)}));
  }
  library.push_back(preset({"amber_anamorphic", "Amber Anamorphic", "Anamorphic", {"anamorphic", "warm", "streak"},
                            amber_anamorphic()}));
  library.push_back(preset({"teal_pill_anamorphic", "Teal Pill", "Anamorphic", {"anamorphic", "teal", "ghosts"},
                            teal_pill_anamorphic()}));
  library.push_back(preset({"modern_prime", "Modern Prime", "Cinematic", {"spherical", "aperture", "ghosts"},
                            modern_prime()}));
  library.push_back(preset({"wide_halo_cine", "Wide Halo", "Cinematic", {"halo", "soft", "dirt"}, wide_halo_cine()}));
  library.push_back(preset({"high_noon", "High Noon", "Sun & Sky", {"sun", "rays", "halo"}, high_noon()}));
  library.push_back(preset({"car_headlight", "Headlight", "Practical", {"car", "lamp", "cool"}, car_headlight()}));
  library.push_back(preset({"sodium_street_lamp", "Sodium Street Lamp", "Practical", {"street", "lamp", "orange"},
                            sodium_street_lamp()}));
  library.push_back(preset({"candle_glow", "Candle", "Practical", {"candle", "flicker", "warm"}, candle_glow()}));
  library.push_back(preset({"seventies_zoom", "Seventies Zoom", "Vintage", {"rainbow", "ghosts", "retro"},
                            seventies_zoom()}));
  library.push_back(preset({"faded_super8", "Faded Super 8", "Vintage", {"film", "dirt", "flicker"},
                            faded_super8()}));
  library.push_back(preset({"warp_core", "Warp Core", "Sci-Fi", {"plasma", "violet", "streak"}, warp_core()}));
  library.push_back(preset({"plasma_burst", "Plasma Burst", "Sci-Fi", {"energy", "green", "burst"}, plasma_burst()}));
  library.push_back(preset({"anime_star", "Anime Star", "Stylized/Cel", {"cel", "star", "hard"}, anime_star()}));
  library.push_back(preset({"comic_burst", "Comic Burst", "Stylized/Cel", {"comic", "rays", "hard"},
                            comic_burst()}));
  library.push_back(preset({"soft_window", "Soft Window", "Subtle", {"soft", "glow"}, soft_window()}));
  library.push_back(preset({"specular_kiss", "Specular Kiss", "Subtle", {"glint", "small", "sparkle"},
                            specular_kiss()}));
  // LF-5: textured looks and the lens-surface library; LF-7: the element improvements
  // (both with stable IDs).
  append_textured_presets(library);
  append_element_presets(library);
  lens_flare_build::append_natural_presets(library);
  return library;
}
} // namespace

const std::vector<LensFlarePreset>& builtin_lens_flare_presets() {
  static const std::vector<LensFlarePreset> library = build_library();
  return library;
}
} // namespace vecto::core
