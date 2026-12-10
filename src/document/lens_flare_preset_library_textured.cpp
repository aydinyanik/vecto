#include "lens_flare_preset_library_textured.hpp"
#include "lens_flare_lens_kit.hpp"

#include <utility>

// LF-5 built-in presets: richer looks with Textured elements (the built-in optical
// textures) and the Lens Surface Library textures, two or three per gallery category.
// Each preset draws its element, ramp stop and curve point IDs from StableIds, so
// building the library never consumes document IDs. Lengths are tuned for a 1920x1080
// artboard like the earlier presets.
namespace vecto::core::lens_flare_build {
namespace {
// Cinematic ----------------------------------------------------------------------

// A curved-blade iris ghost carrying fingerprints from a handled front element.
LensFlareLookValues iris_prime(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 0, 1, .9), {}};
  LensKit lens(look, &ids, 109);
  lens.aperture(7, .7, 18);
  lens.surface_texture(LensFlareSurface::fingerprinted);
  lens.bloom("Core", 1, 13, 250, .34, 2.2, rgb(255, 242, 224));
  lens.veil("Veil", .16, 760, rgb(255, 214, 180));
  lens.ghost("Spot", .2, .4, 8, rgb(255, 204, 150));
  lens.textured("Iris Ghost", .1, "iris_7_curved", -.42, 104, rgb(190, 225, 205));
  lens.ghost("Small Ghost", .12, -.74, 26, rgb(170, 205, 240));
  lens.textured("Far Iris", .05, "iris_9_curved", -1.22, 150, rgb(225, 195, 225));
  lens.dirt("Fingerprints", .3, 1.1, rgb(255, 235, 215));
  return look;
}

// Defocused discs with dust in them, the kind a fast lens throws wide open.
LensFlareLookValues bokeh_ghosts(StableIds& ids) {
  LensFlareLookValues look{macros(1.05, 1, 0, 1.1, 1), {}};
  LensKit lens(look, &ids, 113);
  lens.surface_mix(.6, .3, .1, .1, .35);
  lens.bloom("Core", 1, 14, 260, .36, 2.1, rgb(255, 238, 214));
  lens.veil("Veil", .18, 780, rgb(255, 196, 150));
  lens.textured("Dusty Bokeh", .12, "bokeh_dusty", .3, 54, rgb(255, 220, 180));
  lens.textured("Onion Bokeh", .11, "bokeh_onion", -.36, 92, rgb(195, 225, 205));
  lens.textured("Soap Bokeh", .06, "bokeh_soap_bubble", -.92, 70, rgb(205, 215, 245));
  lens.textured("Cat's Eye", .08, "bokeh_cats_eye", -1.3, 160, rgb(245, 205, 170));
  lens.dirt("Lens Dirt", .2, 1, rgb(255, 232, 205));
  return look;
}

// Anamorphic ---------------------------------------------------------------------

// The blue line of a wide anamorphic: a soft body under a finer, longer line.
LensFlareLookValues blue_line(StableIds& ids) {
  LensFlareLookValues look{macros(1.1, 1, 1, .9, 1.2), {}};
  LensKit lens(look, &ids, 127);
  lens.bloom("Core", 1, 9, 170, .36, 2.4, rgb(205, 222, 255));
  lens.veil("Veil", .14, 700, rgb(90, 130, 255), 2.6);
  auto& body = lens.line("Blue Line", 1.5, 1700, 5, rgb(120, 170, 255));
  body.break_up = .32;
  body.break_size = 140;
  body.break_spread = 8;
  body.break_growth = .9;
  body.break_slide = .3;
  auto& fine = lens.line("Fine Line", .35, 2200, 1.2, rgb(150, 190, 255));
  fine.ray_softness = .3;
  fine.follow = .85;
  fine.break_up = .45;
  fine.break_size = 200;
  fine.break_spread = 6;
  fine.break_growth = .7;
  fine.break_slide = .3;
  lens.ghost("Ghost", .13, .12, 36, rgb(120, 170, 255));
  lens.ghost("Wide Ghost", .07, -.62, 104, rgb(140, 150, 255));
  lens.dirt("Lens Dirt", .22, 1.1, rgb(190, 212, 255));
  return look;
}

// Stacked warm lines under a dull arc, like a wide anamorphic pointed at the sun.
LensFlareLookValues amber_stack(StableIds& ids) {
  LensFlareLookValues look{macros(1.15, 1, .9, 1, 1), {}};
  LensKit lens(look, &ids, 131);
  lens.surface_mix(.5, .4, .1, .2, .35);
  lens.bloom("Core", 1.05, 11, 210, .38, 2.2, rgb(255, 228, 188));
  lens.veil("Veil", .2, 800, rgb(255, 150, 80), 2.2);
  auto& line = lens.line("Amber Line", .8, 1500, 3, rgb(255, 170, 96));
  line.ray_softness = .6;
  line.break_up = .2;
  line.break_size = 240;
  line.break_spread = 5;
  line.break_growth = .8;
  line.break_slide = .3;
  // Fainter lines stacked at uneven distances above and below the main one. Each one
  // lags the light by its own amount and breaks at its own places.
  auto& upper = lens.line("Upper Line", .7, 1100, 2.2, rgb(255, 150, 96));
  upper.offset = -62;
  upper.follow = .9;
  upper.break_up = .34;
  upper.break_size = 170;
  upper.break_spread = 7;
  upper.break_growth = .7;
  upper.break_slide = .3;
  auto& lower = lens.line("Lower Line", .85, 1300, 2.4, rgb(255, 186, 120));
  lower.offset = 48;
  lower.follow = .8;
  lower.break_up = .3;
  lower.break_size = 210;
  lower.break_spread = 6;
  lower.break_growth = .8;
  lower.break_slide = .3;
  auto& far = lens.line("Far Line", .4, 800, 1.6, rgb(235, 130, 110));
  far.offset = 118;
  far.follow = .65;
  far.break_up = .45;
  far.break_size = 120;
  far.break_spread = 9;
  far.break_growth = .6;
  far.break_slide = .3;
  lens.ghost("Ghost", .13, .26, 30, rgb(255, 180, 110));
  lens.ghost("Far Ghost", .07, -.96, 122, rgb(225, 130, 95));
  lens.dirt("Lens Dirt", .2, 1, rgb(255, 214, 170));
  return look;
}

// Sun & Sky ----------------------------------------------------------------------

// A sun on a small aperture: fine diffraction and dust caught in the light.
LensFlareLookValues diffraction_sun(StableIds& ids) {
  LensFlareLookValues look{macros(1.3, 1.1, 0, .8, .9), {}};
  LensKit lens(look, &ids, 137);
  lens.aperture(7, .5, 12);
  lens.surface_texture(LensFlareSurface::dusty);
  lens.bloom("Sun", 1.4, 28, 430, .38, 1.9, rgb(255, 244, 222));
  lens.veil("Veil", .22, 980, rgb(255, 216, 170));
  // Seven blades give fourteen spikes.
  lens.spikes("Diffraction", .9, 14, 760, 1.8, rgb(255, 240, 216), 12);
  lens.ghost("Hex", .12, -.32, 52, rgb(190, 215, 200));
  lens.ghost("Far Hex", .07, -1.12, 110, rgb(225, 190, 160));
  lens.dirt("Dust", .24, 1, rgb(255, 238, 210));
  return look;
}

// A wet-sky sun: a broad faded rainbow arc and soft rays. Showers pass, so the arc slowly
// fades and returns and the wet air thins and thickens, while the sun barely changes.
LensFlareLookValues rainbow_arc_sun(StableIds& ids) {
  LensFlareLookValues look{macros(1.2, 1.15, 0, .9, 1), {}};
  LensKit lens(look, &ids, 139);
  lens.surface_mix(.4, .3, .1, .1, .3);
  auto& sun = lens.bloom("Sun", 1.3, 27, 420, .38, 1.9, rgb(255, 240, 214));
  sun.shimmer = .08;
  sun.shimmer_speed = .12;
  auto& air = lens.veil("Veil", .24, 1000, rgb(255, 205, 165));
  air.shimmer = .35;
  air.shimmer_speed = .25;
  auto& rays = lens.burst("Rays", .2, 90, 460, 1.1, rgb(255, 238, 210));
  rays.shimmer = .35;
  rays.shimmer_speed = .4;
  auto& arc = lens.arc("Rainbow Arc", .05, 570, 60, 74, rgb(255, 240, 225));
  arc.chromatic_spread = .7;
  arc.shimmer = .85;
  arc.shimmer_speed = .22;
  lens.textured("Chromatic Orb", .07, "chromatic_orb", -.46, 72, rgb(235, 235, 225));
  lens.ghost("Ghost", .1, .2, 34, rgb(255, 214, 160));
  lens.ghost("Far Ghost", .06, -1.16, 84, rgb(190, 215, 225));
  return look;
}

// Practical ----------------------------------------------------------------------

// A stage fixture through fog: a ball of rays, wide air glow, a smoky lens surface. The lamp
// is steady; machine fog rolls through its light and the rays thin as it passes.
LensFlareLookValues stage_spot(StableIds& ids) {
  LensFlareLookValues look{macros(1.2, 1.05, 0, .7, .9), {}};
  look.look.fog_evolution = .2;
  LensKit lens(look, &ids, 149);
  lens.aperture(8, .5, 11);
  lens.surface_texture(LensFlareSurface::fogged);
  lens.bloom("Lamp", 1.2, 19, 360, .42, 2, rgb(255, 240, 226));
  auto& fog = lens.veil("Fog", .3, 900, rgb(226, 214, 255));
  fog.shimmer = .45;
  fog.shimmer_speed = .3;
  auto& rays = lens.burst("Rays", .09, 70, 420, 1.1, rgb(255, 236, 220));
  rays.use_aperture = false;
  rays.shimmer = .5;
  rays.shimmer_speed = .55;
  auto& rolling = lens.fan("Rolling Fog", .14, 1400, 360, rgb(222, 212, 255));
  rolling.rainbow = 0;
  rolling.taper = .7;
  rolling.inner_radius = 0;
  rolling.fog = .8;
  rolling.fog_scale = 360;
  rolling.fog_drift = 22;
  lens.ghost("Ghost", .09, -.4, 62, rgb(200, 190, 240));
  lens.dirt("Fog on Glass", .22, 1, rgb(240, 230, 255));
  return look;
}

// Vintage ------------------------------------------------------------------------

// A film camera's light leak beside the flare, with gate flicker and dust. The leak slowly
// swells and fades as the film advances, while each frame holds its own exposure and dust.
LensFlareLookValues leaky_film(StableIds& ids) {
  LensFlareLookValues look{macros(1.05, 1.1, 0, .8, 1), {}};
  LensKit lens(look, &ids, 157);
  lens.flicker(.16, 16, LensFlareFlickerStyle::twitchy);
  lens.surface_mix(.7, .3, .05, .4, .4);
  lens.bloom("Core", 1, 19, 370, .4, 1.9, rgb(255, 220, 170));
  auto& fade = lens.veil("Fade", .24, 900, rgb(255, 165, 100));
  fade.shimmer = .3;
  fade.shimmer_speed = 2;
  auto& leak = lens.textured("Light Leak", .07, "light_leak_warm", 1, 1100, rgb(255, 170, 110));
  leak.face_light = false;
  leak.shimmer = .85;
  leak.shimmer_speed = .6;
  lens.ghost("Ghost", .1, -.34, 70, rgb(235, 170, 120));
  auto& dust = lens.dirt("Dust", .24, 1, rgb(255, 222, 180));
  dust.shimmer = .6;
  dust.shimmer_speed = 16;
  return look;
}

// An old lens wiped with a cloth: a few swirl marks lit up, warm bokeh.
LensFlareLookValues swirl_lens(StableIds& ids) {
  LensFlareLookValues look{macros(1.05, 1.05, 0, .9, 1), {}};
  LensKit lens(look, &ids, 163);
  lens.aperture(9, .75, 20);
  lens.surface_texture(LensFlareSurface::swirl_cleaned);
  lens.bloom("Core", 1, 17, 330, .38, 2, rgb(255, 226, 188));
  lens.veil("Haze", .24, 860, rgb(255, 180, 125));
  lens.textured("Warm Bokeh", .13, "iris_9_curved", -.4, 88, rgb(255, 214, 170));
  lens.ghost("Small Ghost", .1, -.86, 30, rgb(205, 210, 180));
  lens.dirt("Swirl Marks", .11, .8, rgb(255, 225, 195));
  return look;
}

// A catadioptric mirror lens: every defocused light is a donut.
LensFlareLookValues mirror_lens(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, 0, 1, .7), {}};
  LensKit lens(look, &ids, 167);
  lens.bloom("Core", 1, 13, 240, .34, 2.2, rgb(255, 240, 222));
  lens.veil("Veil", .14, 700, rgb(235, 215, 195));
  lens.textured("Donut", .08, "bokeh_mirror_ring", -.4, 94, rgb(245, 225, 200));
  lens.textured("Small Donut", .07, "bokeh_mirror_ring", .34, 34, rgb(225, 225, 215));
  lens.textured("Far Donut", .04, "bokeh_mirror_ring", -1.16, 150, rgb(205, 200, 215));
  return look;
}

// Sci-Fi -------------------------------------------------------------------------

// An unstable reactor: spike ball, uneven corona, a caustic fan in the glass.
LensFlareLookValues spike_reactor(StableIds& ids) {
  LensFlareLookValues look{macros(1.25, 1, .2, 1, 1.2), {}};
  LensKit lens(look, &ids, 173);
  lens.aperture(10, .5, 9);
  // Close to failing: it stutters, the spikes surge, the caustic in the glass swells slowly.
  lens.flicker(.2, 14, LensFlareFlickerStyle::twitchy);
  lens.bloom("Core", 1.15, 15, 300, .4, 2.1, rgb(220, 240, 255));
  lens.veil("Veil", .16, 700, rgb(90, 190, 255));
  auto& spikes = lens.burst("Spikes", .22, 64, 400, 1.3, rgb(140, 215, 255));
  spikes.use_aperture = false;
  spikes.shimmer = .7;
  spikes.shimmer_speed = 2.6;
  lens.shimmer("Corona", .22, 80, 280, rgb(150, 215, 255)).speed = 2.6;
  auto& caustic = lens.textured("Caustic Fan", .07, "caustic_fan", -.56, 200, rgb(150, 220, 255));
  caustic.shimmer = .6;
  caustic.shimmer_speed = .35;
  lens.ghost("Far Ghost", .07, -1.2, 92, rgb(120, 170, 240));
  return look;
}

// Light through a prism: a soft spectrum spilled past the core.
LensFlareLookValues prism_core(StableIds& ids) {
  LensFlareLookValues look{macros(1.15, 1.05, 0, 1, 1.5), {}};
  LensKit lens(look, &ids, 179);
  lens.bloom("Core", 1.1, 13, 260, .38, 2.2, rgb(240, 232, 255));
  lens.veil("Veil", .16, 700, rgb(170, 130, 255));
  // A steady source, so no flicker: only the spectrum slowly breathes, arc and ring apart.
  auto& arc = lens.arc("Prism Arc", .07, 640, 62, 90, rgb(255, 255, 255));
  arc.chromatic_spread = .5;
  arc.shimmer = .55;
  arc.shimmer_speed = .3;
  auto& spectral = lens.ring("Spectral Ring", .022, -.34, 110, 34, rgb(245, 240, 255));
  spectral.chromatic_spread = .7;
  spectral.shimmer = .6;
  spectral.shimmer_speed = .45;
  lens.ghost("Ghost", .1, -.82, 44, rgb(185, 150, 245));
  lens.ghost("Far Ghost", .06, -1.26, 112, rgb(120, 200, 230));
  return look;
}

// A drive exhaust: a fan of green streaks thrown towards the frame centre.
LensFlareLookValues fan_drive(StableIds& ids) {
  LensFlareLookValues look{macros(1.15, 1, .35, 1, 1.2), {}};
  LensKit lens(look, &ids, 181);
  // A low surge through everything, with a fast roar in the exhaust itself.
  lens.flicker(.42, .8);
  lens.bloom("Core", 1.05, 12, 230, .36, 2.3, rgb(220, 255, 232));
  lens.veil("Veil", .14, 640, rgb(70, 225, 150), 1.6);
  auto& exhaust = lens.textured("Streak Fan", .14, "streak_fan", 1, 860, rgb(130, 255, 180));
  exhaust.shimmer = .7;
  exhaust.shimmer_speed = 7;
  lens.ghost("Ghost", .12, -.26, 46, rgb(110, 225, 170));
  lens.ghost("Far Ghost", .07, -1.1, 106, rgb(90, 195, 200));
  return look;
}

// Stylized/Cel -------------------------------------------------------------------

// A drawn sparkle cluster with a clean glint at its centre.
LensFlareLookValues cel_glint(StableIds& ids) {
  LensFlareLookValues look{macros(1.05, .9, 0, .7, .6), {}};
  LensKit lens(look, &ids, 191);
  lens.bloom("Core", .95, 9, 130, .3, 2.6, rgb(255, 254, 246));
  lens.sparkle("Sparkles", .5, 14, 230, 26, rgb(255, 250, 225));
  auto& star = lens.glint("Glint", .9, 4, 330, 1.8, rgb(255, 252, 240), 8);
  star.ray_softness = .15;
  auto& ring = lens.ghost("Ring", .22, -.4, 42, rgb(190, 225, 255));
  ring.fill = .03;
  ring.edge = .6;
  ring.softness = .28;
  return look;
}

// A six-point drawn star on a six-blade lens.
LensFlareLookValues six_point_star(StableIds& ids) {
  LensFlareLookValues look{macros(1.15, 1, 0, .9, .7), {}};
  LensKit lens(look, &ids, 193);
  lens.aperture(6, .15, 15);
  lens.bloom("Core", 1, 12, 180, .32, 2.5, rgb(255, 252, 238));
  lens.glint("Six Points", .5, 6, 310, 1.4, rgb(255, 246, 220), 15);
  auto& hex = lens.ghost("Hex", .24, -.36, 32, rgb(255, 205, 150));
  hex.fill = .5;
  hex.softness = .25;
  auto& far = lens.ghost("Far Hex", .16, -.82, 56, rgb(160, 215, 240));
  far.fill = .4;
  far.softness = .25;
  return look;
}

// Subtle -------------------------------------------------------------------------

// A dusty window pane: nearly no flare, the dust does the work. The daylight holds steady and
// the dust on the glass stays put, while a few specks in the room float slowly through the light.
LensFlareLookValues dusty_window(StableIds& ids) {
  LensFlareLookValues look{macros(.9, 1.15, 0, .4, .8), {}};
  LensKit lens(look, &ids, 197);
  lens.surface_mix(1, 0, 0, 0, .55);
  lens.bloom("Core", .85, 16, 340, .36, 2, rgb(255, 244, 226));
  lens.veil("Wash", .18, 860, rgb(255, 228, 200));
  lens.dirt("Dust", .7, 1, rgb(255, 238, 215));
  lens.ghost("Ghost", .04, -.4, 58, rgb(215, 220, 205));
  auto& air = lens.orbs("Air Dust", .5, 28, 1, 3, 680, rgb(255, 237, 214));
  air.axis = .7;
  air.reach = .65;
  air.edge = 0;
  air.softness = 1;
  air.fill = 1;
  air.drift = 16;
  air.shimmer = .6;
  air.shimmer_speed = .3;
  return look;
}

// Spring light in the air: warm haze with pollen lit near the source. The haze swells slowly
// as the air moves, and loose grains float through the light faster than dust in a still room.
LensFlareLookValues pollen_haze(StableIds& ids) {
  LensFlareLookValues look{macros(.95, 1.1, 0, .4, .7), {}};
  LensKit lens(look, &ids, 199);
  lens.surface_texture(LensFlareSurface::pollen);
  lens.bloom("Core", .9, 17, 360, .38, 1.9, rgb(255, 234, 196));
  auto& haze = lens.veil("Haze", .24, 900, rgb(255, 212, 140));
  haze.shimmer = .5;
  haze.shimmer_speed = .2;
  auto& pollen = lens.dirt("Pollen", .55, 1, rgb(255, 226, 170));
  pollen.highlights = .3;
  auto& grains = lens.orbs("Pollen Motes", .5, 32, 1, 3, 820, rgb(255, 219, 153));
  grains.axis = .6;
  grains.reach = .65;
  grains.edge = 0;
  grains.softness = 1;
  grains.fill = 1;
  grains.drift = 24;
  grains.shimmer = .7;
  grains.shimmer_speed = .5;
  return look;
}
} // namespace

void append_textured_presets(std::vector<LensFlarePreset>& library) {
  using Builder = LensFlareLookValues (*)(StableIds&);
  struct Entry final {
    std::string_view id, name, category;
    std::vector<std::string> tags;
    Builder build;
  };
  const std::vector<Entry> entries{
      {"iris_prime", "Iris Prime", "Cinematic", {"iris", "texture", "fingerprints"}, iris_prime},
      {"bokeh_ghosts", "Bokeh Ghosts", "Cinematic", {"bokeh", "texture", "ghosts"}, bokeh_ghosts},
      {"blue_line_anamorphic", "Blue Line", "Anamorphic", {"anamorphic", "blue", "texture"}, blue_line},
      {"amber_stack", "Amber Stack", "Anamorphic", {"anamorphic", "warm", "texture"}, amber_stack},
      {"diffraction_sun", "Diffraction Sun", "Sun & Sky", {"sun", "diffraction", "dust"}, diffraction_sun},
      {"rainbow_arc_sun", "Rainbow Arc Sun", "Sun & Sky", {"sun", "rainbow", "rays"}, rainbow_arc_sun},
      {"stage_spot", "Stage Spot", "Practical", {"stage", "spikes", "fog"}, stage_spot},
      {"leaky_film", "Leaky Film", "Vintage", {"film", "leak", "flicker"}, leaky_film},
      {"swirl_lens", "Swirl Lens", "Vintage", {"bokeh", "swirls", "warm"}, swirl_lens},
      {"mirror_lens", "Mirror Lens", "Vintage", {"mirror", "donut", "bokeh"}, mirror_lens},
      {"spike_reactor", "Spike Reactor", "Sci-Fi", {"spikes", "plasma", "caustic"}, spike_reactor},
      {"prism_core", "Prism Core", "Sci-Fi", {"prism", "violet", "rainbow"}, prism_core},
      {"fan_drive", "Fan Drive", "Sci-Fi", {"streak", "green", "fan"}, fan_drive},
      {"cel_glint", "Cel Glint", "Stylized/Cel", {"cel", "glint", "sparkle"}, cel_glint},
      {"six_point_star", "Six-Point Star", "Stylized/Cel", {"star", "cel", "hex"}, six_point_star},
      {"dusty_window", "Dusty Window", "Subtle", {"soft", "dust", "window"}, dusty_window},
      {"pollen_haze", "Pollen Haze", "Subtle", {"soft", "pollen", "haze"}, pollen_haze},
  };
  for (const auto& entry : entries) {
    StableIds ids(entry.id);
    auto look = entry.build(ids);
    LensFlarePreset preset;
    preset.id = std::string(entry.id);
    preset.name = std::string(entry.name);
    preset.category = std::string(entry.category);
    preset.tags = entry.tags;
    preset.builtin = true;
    preset.values.look = std::move(look.look);
    preset.values.elements = std::move(look.elements);
    library.push_back(std::move(preset));
  }
}
} // namespace vecto::core::lens_flare_build
