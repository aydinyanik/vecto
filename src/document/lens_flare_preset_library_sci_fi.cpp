#include "lens_flare_preset_library_catalog.hpp"

#include <tuple>

namespace vecto::core::lens_flare_build {
namespace {
// A disc of hot matter seen nearly edge on, a tilted ellipse around an airless moon: nothing
// glows against the moon itself, because it has no atmosphere to catch the light.
LensFlareLookValues accretion_ring(StableIds& ids) {
  LensFlareLookValues look{macros(1.1, 1, 0, .4, 1.1), {}};
  LensKit lens(look, &ids, 353);
  // The body sits in the disk's hole, as a Glow cannot pass behind it.
  auto& disk = lens.bloom("Disk", .7, 0, 300, 1.8, 2, rgb(255, 255, 255));
  disk.inner_radius = 158;
  disk.inner_softness = 40;
  disk.aspect = 5;
  disk.angle = -14;
  // The disk swells slowly, the moon and the stars stay calm.
  disk.shimmer = .7;
  disk.shimmer_speed = .3;
  lens.ramp(disk, {{0, rgb(255, 240, 210)}, {.3, rgb(255, 170, 90)}, {.65, rgb(190, 60, 30)}, {1, rgb(30, 6, 10)}});
  // The light is the partly lit body itself: it replaces the light's disc.
  auto& body = lens.moon("Lit Body", 1, 150, .55, rgb(255, 248, 240));
  body.rotation = 200;
  body.seed = 1;
  lens.ghost("Far Ghost", .05, -.9, 90, rgb(220, 130, 90));
  // Far stars around it, each pulsing in its own time: so small that a sparkle's spikes fall
  // under a pixel and only a tiny dot is left. A star cannot shine through a solid moon: these
  // seeds keep every star clear of its disc, which needs Motion Twinkle off, since it would
  // reshuffle the stars as the light moves.
  for (const auto& [name, amount, radius, size, seed] :
       {std::tuple{"Far Stars", 5., 900., 2., 10}, std::tuple{"Near Stars", 6., 520., 1.5, 26}}) {
    auto& stars = lens.sparkle(name, amount, 32, radius, size, rgb(235, 238, 255));
    stars.seed = seed;
    stars.motion_twinkle = 0;
    stars.speed = .25;
    stars.variation = .7;
    stars.thickness = .7;
    stars.thickness_jitter = .6;
  }
  return look;
}

// A spinning star's beam, nearly vertical and pulsing, with the rings it throws off.
LensFlareLookValues pulsar_beacon(StableIds& ids) {
  LensFlareLookValues look{macros(1.1, 1, 0, .5, 1.2), {}};
  LensKit lens(look, &ids, 359);
  // A spinning star is a metronome: an even flash, twice a second, with everything following it.
  lens.flicker(.75, 2, LensFlareFlickerStyle::pulse);
  lens.bloom("Core", 1.1, 10, 200, .38, 2.4, rgb(225, 240, 255));
  lens.veil("Veil", .22, 680, rgb(90, 130, 255), .3, 12);
  auto& beam = lens.line("Beam", .8, 1400, 9, rgb(255, 255, 255), 78);
  beam.ray_softness = 1;
  beam.glow_width = 7;
  beam.asymmetry = .2;
  lens.ramp(beam, {{0, rgb(220, 240, 255)}, {.5, rgb(110, 190, 255)}, {1, rgb(170, 90, 255)}});
  auto& inner = lens.ring("Inner Pulse", .02, 1, 180, 14, rgb(170, 210, 255));
  inner.ring_side_falloff = .7;
  inner.edge_wobble = .7;
  auto& outer = lens.ring("Outer Pulse", .012, 1, 360, 18, rgb(190, 180, 255));
  outer.ring_side_falloff = .9;
  outer.edge_wobble = .8;
  lens.ghost("Far Ghost", .06, -1.1, 70, rgb(140, 160, 255));
  return look;
}
} // namespace

void append_sci_fi_presets(std::vector<LensFlarePreset>& library) {
  append_preset_entries(library, "Sci-Fi",
                        {
                            {"accretion_ring", "Accretion Ring", {"space", "ring", "warm"}, accretion_ring},
                            {"pulsar_beacon", "Pulsar Beacon", {"space", "beam", "pulse"}, pulsar_beacon},
                        });
}
} // namespace vecto::core::lens_flare_build
