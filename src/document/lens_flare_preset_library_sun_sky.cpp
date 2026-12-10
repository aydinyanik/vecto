#include "lens_flare_preset_library_catalog.hpp"

namespace vecto::core::lens_flare_build {
namespace {
// Ice crystals in thin cloud: the 22 degree halo with a bright patch on each side of the
// sun, level with it, and a faint line through all three. The cloud carrying the crystals
// drifts, so each patch swells and fades on its own over several seconds, the two sides out
// of step, while the sun behind it hardly changes. Seen past trees in the wind, moving leaves
// keep partly covering the sun, so the whole flare also dims and recovers together: a slow
// sway of the branches with a quicker flutter on top.
LensFlareLookValues sun_dogs(StableIds& ids) {
  LensFlareLookValues look{macros(1.15, 1, 0, .35, .9), {}};
  LensKit lens(look, &ids, 313);
  lens.flicker(.4, 2.2);
  auto& sun = lens.bloom("Sun", 1.3, 24, 300, .36, 2, rgb(255, 248, 236));
  sun.shimmer = .06;
  sun.shimmer_speed = .12;
  auto& sky = lens.veil("Sky", .16, 900, rgb(190, 212, 240));
  sky.shimmer = .25;
  sky.shimmer_speed = .25;
  auto& halo = lens.ring("Ice Halo", .07, 1, 430, 34, rgb(255, 235, 215));
  halo.chromatic_spread = .25;
  halo.ring_side_falloff = .25;
  halo.edge_wobble = .2;
  halo.shimmer = .75;
  halo.shimmer_speed = .3;
  // Mirrored by Angle, so the red edge of the split faces the sun on both sides.
  const struct {
    double side, breath;
  } dogs[]{{90, .33}, {270, .46}};
  for (const auto& entry : dogs) {
    auto& dog = lens.line("Sun Dog", 1.3, 620, 26, rgb(255, 232, 205), entry.side);
    dog.offset = 430;
    dog.taper = .3;
    dog.ray_softness = 1;
    dog.glow_width = 3;
    dog.chromatic_split = 14;
    dog.asymmetry = 0;
    dog.shimmer = .75;
    dog.shimmer_speed = entry.breath;
  }
  auto& line = lens.line("Parhelic Line", .32, 1500, 2.4, rgb(255, 245, 235));
  line.ray_softness = 1;
  line.shimmer = .8;
  line.shimmer_speed = .25;
  return look;
}

// The moon through thin cloud: a pale aureole with a brown rim, then faint coloured rings
// close around it. No ghosts, because the cloud does this, not the lens.
LensFlareLookValues moon_corona(StableIds& ids) {
  LensFlareLookValues look{macros(.95, 1, 0, .2, .8), {}};
  LensKit lens(look, &ids, 317);
  lens.bloom("Moon", .9, 13, 190, .5, 2, rgb(226, 235, 255));
  auto& aureole = lens.bloom("Aureole", .85, 0, 300, 1.4, 1.9, rgb(255, 255, 255));
  lens.ramp(aureole, {{0, rgb(225, 235, 255)}, {.45, rgb(245, 228, 200)}, {.72, rgb(205, 125, 80)}, {1, rgb(60, 45, 75)}});
  auto& first = lens.ring("First Ring", .05, 1, 330, 26, rgb(225, 240, 225));
  first.chromatic_spread = .45;
  first.ring_side_falloff = .2;
  first.streaks = .15;
  auto& second = lens.ring("Second Ring", .028, 1, 500, 40, rgb(235, 215, 225));
  second.chromatic_spread = .5;
  second.ring_side_falloff = .3;
  second.streaks = .15;
  lens.veil("Night Air", .1, 720, rgb(70, 90, 140));
  return look;
}

// Light through a gap, seen in dusty air: a bunch of long beams of uneven width and reach,
// nearly white at their source and dying away across the frame, with dark air between
// them and a fine grain of dust. The light is in the air, not in the lens, so there are
// no ghosts and no spectrum. Most of the look is the steep fall along each beam. Dust drifts
// slowly through the light, so each beam breathes at its own pace and the grain wanders.
LensFlareLookValues light_shafts(StableIds& ids) {
  LensFlareLookValues look{macros(1.1, 1, 0, 0, 0), {}};
  LensKit lens(look, &ids, 331);
  // Cool colours, because the default warm Light Color multiplies them to a neutral white.
  // A hot glow past the light's disc: it swallows the disc's edge, so the core melts into
  // the beams meeting there rather than sitting on them.
  lens.bloom("Source", 1.4, 15, 300, .1, 3, rgb(216, 234, 255));
  // Hand-placed: bunched and uneven, relative to the line towards the frame centre.
  const struct {
    double direction, spread, length, amount, breath;
  } beams[]{{-58, 12, 2200, .7, .17}, {-36, 5, 2100, 2.2, .31}, {-25, 7, 1500, 1, .23},   {-8, 17, 1700, 1.2, .14},
            {7, 4, 1300, 1.5, .37},   {14, 6, 1200, 2, .26},    {24, 4, 1100, 1.9, .41},   {34, 8, 1200, 1.5, .2},
            {48, 4.5, 1000, 1.6, .34}, {57, 7, 800, .9, .19}};
  for (const auto& beam : beams) {
    auto& shaft = lens.fan("Shaft", beam.amount, beam.length, beam.spread, rgb(255, 255, 255));
    lens.ramp(shaft, {{0, rgb(216, 234, 255)}, {.5, rgb(208, 228, 250)}, {1, rgb(192, 214, 244)}});
    shaft.cone_direction = 180 + beam.direction;
    shaft.cone_softness = beam.spread * .5 + 1;
    shaft.cone_focus = .6;
    shaft.rainbow = 0;
    shaft.taper = 1;
    shaft.inner_radius = 0;
    shaft.fog = .2;
    shaft.fog_scale = 70;
    shaft.fog_drift = 8;
    shaft.shimmer = .3;
    shaft.shimmer_speed = beam.breath;
  }
  // The air itself, faintly lit around the source, in broad soft haze.
  auto& air = lens.fan("Dusty Air", .05, 2200, 360, rgb(206, 224, 244));
  air.rainbow = 0;
  air.taper = .8;
  air.inner_radius = 0;
  air.fog = .3;
  air.fog_scale = 500;
  air.fog_drift = 5;
  return look;
}

// A golden light high above in smoky air: broad shafts on each side, stepping down in
// brightness towards the outside with no gaps, and a tight bundle of thin bright beams down
// the middle that carries much further than the shafts around it. Smoke rolls faster and
// thicker than dust: the thin beams come and go with it, the broad shafts barely change.
LensFlareLookValues golden_shafts(StableIds& ids) {
  LensFlareLookValues look{macros(1.1, 1, 0, 0, 0), {}};
  look.look.fog_evolution = .18;
  LensKit lens(look, &ids, 337);
  // A hot glow past the light's disc: it swallows the disc's edge, so the core melts into
  // the beams meeting there rather than sitting on them.
  lens.bloom("Source", 1.4, 17, 340, .1, 3, rgb(255, 224, 170));
  const ColorStops gold{{0, rgb(255, 228, 165)}, {.4, rgb(255, 178, 72)}, {1, rgb(216, 116, 32)}};
  // Each side steps down towards the outside with no gap: a dim wide wedge, and a brighter
  // one overlapping its inner part. Twice as bright on screen takes about 4.5 times the light.
  const struct {
    double direction, spread, amount;
  } steps[]{{-32, 34, .14}, {-21, 24, .42}, {30, 30, .13}, {19, 22, .4}};
  for (const auto& step : steps) {
    auto& shaft = lens.fan("Side Shaft", step.amount, 2800, step.spread, rgb(255, 255, 255));
    lens.ramp(shaft, gold);
    shaft.cone_direction = 180 + step.direction;
    shaft.cone_softness = 3;
    shaft.cone_focus = .6;
    shaft.rainbow = 0;
    shaft.taper = .45;
    shaft.inner_radius = 0;
    shaft.fog = .15;
    shaft.fog_scale = 340;
    shaft.fog_drift = 14;
    shaft.shimmer = .12;
    shaft.shimmer_speed = .13;
  }
  // The middle: a glow to fill between the beams, then the beams themselves.
  auto& middle = lens.fan("Middle Glow", .6, 2800, 22, rgb(255, 255, 255));
  lens.ramp(middle, gold);
  middle.cone_direction = 180;
  middle.cone_focus = .6;
  middle.cone_softness = 3;
  middle.rainbow = 0;
  middle.taper = .45;
  middle.inner_radius = 0;
  middle.fog = .3;
  middle.fog_scale = 340;
  middle.fog_drift = 14;
  middle.shimmer = .15;
  middle.shimmer_speed = .21;
  const struct {
    double direction, spread, length, amount, breath;
  } beams[]{{-13.5, 1.4, 2300, .6, .62}, {-10.5, 2.2, 2600, 1, .38}, {-7.5, 1, 2200, .7, .71},
            {-5.5, 2.6, 2800, 1.3, .33}, {-2.8, 1.2, 2500, .9, .55}, {-.8, 2, 2900, 1.4, .29},
            {1.8, 1, 2300, .8, .66},     {3.8, 3, 2800, 1.2, .35},   {6.6, 1.2, 2400, .8, .58},
            {8.8, 2.2, 2700, 1.1, .42},  {11.8, 1.2, 2200, .6, .74}, {14.2, 1.8, 2400, .6, .47}};
  for (const auto& beam : beams) {
    auto& shaft = lens.fan("Beam", beam.amount, beam.length, beam.spread, rgb(255, 255, 255));
    lens.ramp(shaft, gold);
    shaft.cone_direction = 180 + beam.direction;
    shaft.cone_softness = beam.spread * .3 + .3;
    shaft.cone_focus = .6;
    shaft.rainbow = 0;
    shaft.taper = .5;
    shaft.inner_radius = 0;
    shaft.fog = .2;
    shaft.fog_scale = 340;
    shaft.fog_drift = 14;
    shaft.shimmer = .45;
    shaft.shimmer_speed = beam.breath;
  }
  // The air around the light, so it does not sit on pure black.
  auto& air = lens.fan("Smoky Air", .02, 1800, 360, rgb(255, 196, 120));
  air.rainbow = 0;
  air.taper = .8;
  air.inner_radius = 0;
  air.fog = .35;
  air.fog_scale = 340;
  air.fog_drift = 14;
  return look;
}

// A sun pillar: ice crystals over a low sun throw a soft column straight up from it. The
// crystals are drifting, so the column is mottled and its patches roll slowly while fine
// glints come and go. Nothing buzzes.
LensFlareLookValues sun_pillar(StableIds& ids) {
  LensFlareLookValues look{macros(1.1, 1, 0, 0, 0), {}};
  look.look.fog_evolution = .3;
  LensKit lens(look, &ids, 383);
  lens.bloom("Sun", 1.2, 20, 260, .4, 2.2, rgb(255, 210, 150));
  auto& sky = lens.veil("Low Sky", .14, 800, rgb(255, 170, 110), 1.6);
  sky.shimmer = .12;
  sky.shimmer_speed = .3;
  // The column keeps its width: a soft line, breathing slowly as the crystals drift.
  auto& body = lens.line("Pillar", 2.8, 1500, 40, rgb(255, 190, 124), 90);
  body.ray_softness = 1;
  body.taper = .2;
  body.glow_width = 1;
  body.asymmetry = -.5;
  body.break_edge = 0;
  body.length_growth = 0;
  body.shimmer = .28;
  body.shimmer_speed = .35;
  // Rolling patches of crystals higher up, where a fan's point would not show.
  const ColorStops warm{{0, rgb(255, 204, 150)}, {.5, rgb(255, 176, 112)}, {1, rgb(235, 130, 90)}};
  auto& patches = lens.fan("Crystal Patches", .55, 1250, 5, rgb(255, 255, 255));
  lens.ramp(patches, warm);
  patches.face_light = false;
  patches.cone_direction = -90;
  patches.cone_softness = 2.4;
  patches.rainbow = 0;
  patches.taper = .35;
  patches.inner_radius = 340;
  patches.inner_softness = 300;
  patches.fog = .85;
  patches.fog_scale = 110;
  auto& glints = lens.shimmer("Crystal Glints", .25, 70, 900, rgb(255, 214, 170));
  glints.face_light = false;
  glints.cone_direction = -90;
  glints.cone_spread = 8;
  glints.cone_softness = 3;
  glints.speed = 3;
  glints.ray_softness = .8;
  return look;
}
} // namespace

void append_sun_sky_presets(std::vector<LensFlarePreset>& library) {
  append_preset_entries(library, "Sun & Sky",
                        {
                            {"sun_dogs", "Sun Dogs", {"sun", "halo", "ice"}, sun_dogs},
                            {"moon_corona", "Moon Corona", {"moon", "night", "rings"}, moon_corona},
                            {"light_shafts", "Light Shafts", {"sun", "haze", "rays", "atmosphere"}, light_shafts},
                            {"golden_shafts", "Golden Shafts", {"sun", "smoke", "rays", "atmosphere"}, golden_shafts},
                            {"sun_pillar", "Sun Pillar", {"sun", "ice", "column"}, sun_pillar},
                        });
}
} // namespace vecto::core::lens_flare_build
