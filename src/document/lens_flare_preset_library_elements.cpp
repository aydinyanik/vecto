#include "lens_flare_preset_library_elements.hpp"
#include "lens_flare_lens_kit.hpp"

#include <utility>

// LF-7 built-in presets: one or two per gallery category, each built around the element
// improvements. Element, ramp stop and curve point IDs come from StableIds; lengths are
// tuned for a 1920x1080 artboard like the earlier presets.
namespace vecto::core::lens_flare_build {
namespace {
// Anamorphic ---------------------------------------------------------------------

// A soft blue line with a faded spectral streak floating a little above the light.
LensFlareLookValues rainbow_rail(StableIds& ids) {
  LensFlareLookValues look{macros(1, 1, .6, 1, 1), {}};
  LensKit lens(look, &ids, 211);
  lens.bloom("Core", 1, 12, 240, .34, 2.1, rgb(235, 245, 255));
  lens.veil("Veil", .12, 680, rgb(120, 160, 255), 2.2);
  auto& main = lens.line("Blue Line", 1, 1500, 4, rgb(255, 255, 255));
  lens.ramp(main, {{0, rgb(210, 228, 255)}, {.4, rgb(120, 170, 255)}, {1, rgb(90, 110, 240)}});
  main.break_up = .22;
  main.break_size = 210;
  main.break_spread = 6;
  main.break_growth = .8;
  main.break_slide = .3;
  auto& rail = lens.line("Rainbow Rail", .75, 1200, 3.4, rgb(255, 255, 255));
  rail.offset = -46;
  rail.follow = .8;
  rail.rainbow = .6;
  rail.inner_radius = 130;
  rail.inner_softness = 260;
  rail.ray_softness = .8;
  rail.break_up = .48;
  rail.break_size = 110;
  rail.break_spread = 6;
  rail.break_growth = .7;
  rail.break_slide = .3;
  lens.ghost("Ghost", .13, .3, 26, rgb(150, 200, 255));
  lens.ghost("Far Ghost", .08, -.82, 76, rgb(205, 170, 250));
  return look;
}

// A pale line whose edges split into red and blue, longer on one side.
LensFlareLookValues split_line(StableIds& ids) {
  LensFlareLookValues look{macros(1.05, 1, .75, 1, 1.1), {}};
  LensKit lens(look, &ids, 223);
  lens.bloom("Core", 1.05, 11, 230, .36, 2.2, rgb(230, 250, 255));
  auto& line = lens.line("Split Line", 1.1, 1700, 4, rgb(190, 235, 255));
  line.chromatic_split = 2.4;
  line.asymmetry = .28;
  line.ray_softness = .45;
  line.break_up = .36;
  line.break_size = 130;
  line.break_spread = 5;
  line.break_growth = .3;
  line.break_slide = .3;
  lens.veil("Veil", .12, 640, rgb(120, 200, 235), 2.4);
  auto& bokeh = lens.ghost("Textured Ghost", .12, -.4, 86, rgb(190, 225, 240));
  lens.fill_with(bokeh, "bokeh_dusty");
  bokeh.fill_gradient = .3;
  lens.ghost("Far Ghost", .07, -1.16, 118, rgb(150, 200, 235));
  return look;
}

// Cinematic ----------------------------------------------------------------------

// Out-of-focus motes hanging in the air, lit only near the light. They float through the air
// on their own paths and catch the light as they turn, the fine ones quicker than the large.
LensFlareLookValues orb_drift(StableIds& ids) {
  LensFlareLookValues look{macros(.95, 1, 0, .9, 1), {}};
  LensKit lens(look, &ids, 227);
  lens.aperture(0, .6);
  lens.bloom("Core", 1, 14, 260, .36, 2.1, rgb(255, 242, 224));
  lens.veil("Veil", .16, 720, rgb(255, 214, 180));
  auto& motes = lens.orbs("Motes", .34, 22, 8, 54, 860, rgb(255, 232, 205));
  motes.axis = .55;
  motes.reach = .55;
  motes.drift = 32;
  motes.shimmer = .7;
  motes.shimmer_speed = .9;
  auto& fine = lens.orbs("Fine Motes", .3, 20, 3, 12, 620, rgb(225, 235, 255));
  fine.axis = .85;
  fine.drift = 55;
  fine.shimmer = .75;
  fine.shimmer_speed = 1.4;
  lens.ghost("Ghost", .08, -.5, 70, rgb(190, 215, 225));
  return look;
}

// Sun & Sky ----------------------------------------------------------------------

// A sun low in hazy air: a dim spectral fan leaning to the frame centre, fine dust. Haze
// rolls through the fan, and the motes catch the light slowly as they drift.
LensFlareLookValues sun_fan(StableIds& ids) {
  LensFlareLookValues look{macros(1.2, 1.1, 0, .8, 1), {}};
  LensKit lens(look, &ids, 229);
  lens.bloom("Sun", 1.3, 27, 420, .38, 1.9, rgb(255, 240, 214));
  auto& haze = lens.veil("Veil", .24, 940, rgb(255, 205, 150));
  haze.shimmer = .35;
  haze.shimmer_speed = .2;
  auto& rays = lens.burst("Rays", .22, 100, 520, 1.1, rgb(255, 234, 200));
  rays.shimmer = .3;
  rays.shimmer_speed = .35;
  rays.cone_direction = 180;
  rays.cone_spread = 240;
  rays.cone_softness = 80;
  auto& fan = lens.fan("Sun Fan", .08, 760, 58, rgb(255, 245, 230));
  fan.inner_radius = 160;
  fan.inner_softness = 220;
  fan.fog = .55;
  fan.fog_scale = 380;
  fan.fog_drift = 10;
  fan.shimmer = .5;
  fan.shimmer_speed = .25;
  auto& dust = lens.orbs("Dust", .2, 16, 5, 26, 902, rgb(255, 232, 195));
  dust.axis = .6;
  dust.drift = 18;
  dust.shimmer = .7;
  dust.shimmer_speed = .4;
  lens.ghost("Ghost", .08, -.5, 72, rgb(200, 215, 200));
  return look;
}

// Sci-Fi -------------------------------------------------------------------------

// A gate of light: a torn spectral ring around the core and a soft fan through it.
LensFlareLookValues spectral_gate(StableIds& ids) {
  LensFlareLookValues look{macros(1.15, 1, 0, 1, 1.4), {}};
  LensKit lens(look, &ids, 233);
  lens.bloom("Core", 1.1, 14, 270, .36, 2.2, rgb(240, 236, 255));
  lens.veil("Veil", .14, 680, rgb(150, 130, 255));
  auto& gate = lens.ring("Gate", .036, 1, 250, 48, rgb(255, 255, 255));
  gate.chromatic_spread = .7;
  gate.edge_wobble = .6;
  // The ring tears slowly and the fan rolls through it like smoke.
  gate.shimmer = .5;
  gate.shimmer_speed = .5;
  auto& fan = lens.fan("Fan", .14, 720, 44, rgb(250, 245, 255));
  fan.inner_radius = 220;
  fan.inner_softness = 160;
  fan.fog = .7;
  fan.fog_scale = 320;
  fan.fog_drift = 16;
  look.look.fog_evolution = .2;
  lens.shimmer("Corona", .16, 70, 240, rgb(210, 200, 255)).speed = 2;
  lens.ghost("Far Ghost", .08, -1.1, 104, rgb(170, 140, 245));
  return look;
}

// Stylized/Cel -------------------------------------------------------------------

// A flat coloured halo with a graded hole, the hand-painted anime halo.
LensFlareLookValues cel_halo(StableIds& ids) {
  LensFlareLookValues look{macros(1.1, 1, 0, .8, .7), {}};
  LensKit lens(look, &ids, 239);
  auto& halo = lens.bloom("Halo", 1.2, 0, 420, 2.4, 2.2, rgb(255, 255, 255));
  halo.inner_radius = 58;
  halo.inner_softness = 40;
  lens.ramp(halo, {{0, rgb(255, 216, 140)}, {.22, rgb(255, 150, 160)}, {.45, rgb(120, 150, 255)}, {1, rgb(40, 50, 140)}});
  lens.bloom("Core", 1, 11, 110, .3, 2.8, rgb(255, 254, 246));
  auto& star = lens.glint("Star", .9, 4, 300, 1.8, rgb(255, 252, 240), 6);
  star.ray_softness = .15;
  auto& hex = lens.ghost("Hex", .2, -.5, 28, rgb(255, 205, 150));
  hex.fill = .5;
  hex.softness = .25;
  return look;
}

// Vintage ------------------------------------------------------------------------

// Onion-ring ghosts from a moulded aspheric, under a small uneven star.
LensFlareLookValues onion_prime(StableIds& ids) {
  LensFlareLookValues look{macros(1.05, 1, 0, 1, 1), {}};
  LensKit lens(look, &ids, 241);
  lens.aperture(9, .65, 14);
  lens.surface_mix(.45, .4, .15, .1, .3);
  lens.bloom("Core", 1, 15, 290, .36, 2.1, rgb(255, 234, 204));
  lens.veil("Veil", .2, 800, rgb(255, 190, 135));
  auto& star = lens.burst("Star", .3, 60, 360, 1.1, rgb(255, 232, 198));
  star.inner_radius = 16;
  auto& onion = lens.ghost("Onion Ghost", .13, -.38, 96, rgb(235, 215, 185));
  lens.fill_with(onion, "bokeh_onion");
  onion.fill_gradient = .2;
  auto& small = lens.ghost("Small Onion", .11, .34, 30, rgb(225, 225, 190));
  lens.fill_with(small, "bokeh_onion");
  lens.ghost("Far Ghost", .07, -1.2, 130, rgb(190, 195, 225));
  lens.dirt("Lens Dirt", .16, .9, rgb(255, 228, 196));
  return look;
}
} // namespace

void append_element_presets(std::vector<LensFlarePreset>& library) {
  using Builder = LensFlareLookValues (*)(StableIds&);
  struct Entry final {
    std::string_view id, name, category;
    std::vector<std::string> tags;
    Builder build;
  };
  const std::vector<Entry> entries{
      {"rainbow_rail", "Rainbow Rail", "Anamorphic", {"anamorphic", "rainbow", "streak"}, rainbow_rail},
      {"split_line", "Split Line", "Anamorphic", {"anamorphic", "chromatic", "bokeh"}, split_line},
      {"orb_drift", "Orb Drift", "Cinematic", {"orbs", "bokeh", "soft"}, orb_drift},
      {"sun_fan", "Sun Fan", "Sun & Sky", {"sun", "rays", "orbs"}, sun_fan},
      {"spectral_gate", "Spectral Gate", "Sci-Fi", {"ring", "rainbow", "fan"}, spectral_gate},
      {"cel_halo", "Cel Halo", "Stylized/Cel", {"cel", "halo", "rainbow"}, cel_halo},
      {"onion_prime", "Onion Prime", "Vintage", {"bokeh", "texture", "star"}, onion_prime},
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
