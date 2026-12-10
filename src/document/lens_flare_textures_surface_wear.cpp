#include "lens_flare_texture_marks.hpp"

#include <cmath>
#include <vector>

// Variations of the everyday lens surfaces: the same kinds of dirt as
// lens_flare_textures_surface.cpp in a different amount, scale or direction. Every random
// value is drawn into a local first, so the textures are the same on every compiler.
namespace vecto::core::lens_flare_texture {
namespace {
// A walk with a slowly changing curvature: hairs and fibres bend, they do not zigzag.
struct Walk final {
  double u, v, heading, curve;
};

void step_walk(Walk& walk, Random& random, double step, double restlessness) {
  const double change = random.range(-restlessness, restlessness);
  walk.curve = walk.curve * .985 + change;
  walk.heading += walk.curve * step;
  walk.u += std::cos(walk.heading) * step;
  walk.v += std::sin(walk.heading) * step;
}

// One thread of a fungus colony: wandering, thinning, forking at uneven angles.
void grow_thread(Canvas& canvas, Random& random, Walk walk, double length, double width, double strength, int depth) {
  const int pieces = std::max(4, int(length / .01));
  const double step = length / pieces;
  for (int k = 0; k < pieces; ++k) {
    const double t = double(k) / pieces;
    const double from_u = walk.u;
    const double from_v = walk.v;
    step_walk(walk, random, step, 1.1);
    const double thin = width * (1. - .65 * t);
    const double faded = strength * (1. - .6 * t);
    stroke(canvas, {from_u, from_v, walk.u, walk.v, thin, thin, faded, faded});
    const double chance = random.next();
    if (depth > 0 && chance < .09) {
      const double spread = random.range(.3, 1.);
      const double side = random.next() < .5 ? -1. : 1.;
      const double fork = spread * side;
      const double share = random.range(.35, .75);
      grow_thread(canvas, random, {walk.u, walk.v, walk.heading + fork, walk.curve * .5}, length * share * (1. - t * .5),
                  width * .8, strength * .9, depth - 1);
    }
  }
}
} // namespace

void fine_dust(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .025 * fbm(u * 3., v * 3., s + 71u, 3); });
  Random random(s + 2101u);
  // An even veil of the smallest specks, with hardly anything large among them.
  for (int i = 0; i < 9000; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double accept = random.next();
    const double radius = log_range(random, .0008, .0023);
    const double strength = random.range(.45, 1.);
    if (accept > .55 + .7 * fbm(u * 1.6 + 3., v * 1.6, s + 72u, 2)) continue;
    dust_grain(canvas, u, v, radius, strength, random);
  }
  dust_fibres(canvas, random, 3);
  for (int i = 0; i < 24; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = log_range(random, .004, .012);
    const double strength = random.range(.05, .14);
    dust_blur(canvas, u, v, radius, strength);
  }
}

void heavy_dust(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  const auto gathered = [s](double u, double v) {
    return smooth(.34, .7, fbm(u * 1.5 + 2., v * 1.5 - 1., s + 73u, 4)) * .75 + .25 * smooth(.5, 1.25, std::hypot(u, v));
  };
  canvas.each([&](double u, double v, double* out) {
    out[0] = gathered(u, v) * (.05 + .13 * fbm(u * 14., v * 14., s + 74u, 3));
  });
  Random random(s + 2202u);
  for (int i = 0; i < 7000; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double accept = random.next();
    const double radius = log_range(random, .0012, .0055);
    const double strength = random.range(.4, 1.);
    if (accept > gathered(u, v) + .05) continue;
    dust_grain(canvas, u, v, radius, strength, random);
  }
  // Big grains, out of focus on the glass.
  for (int i = 0; i < 300; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double accept = random.next();
    const double radius = log_range(random, .007, .034);
    const double strength = random.range(.08, .22);
    if (accept > gathered(u, v) + .15) continue;
    dust_blur(canvas, u, v, radius, strength);
  }
  // Clumps of dust held together by fibres.
  for (int clump = 0; clump < 14; ++clump) {
    const double cu = random.signed_unit();
    const double cv = random.signed_unit();
    for (int i = 0; i < 12; ++i) {
      const double angle = random.range(0., 2. * kPi);
      const double length = random.range(.012, .05);
      const double start = random.range(0., .018);
      const double strength = random.range(.35, .8);
      const double u = cu + std::cos(angle) * start;
      const double v = cv + std::sin(angle) * start;
      // Its own direction, not away from the centre: fibres tangle, and rays read as a star.
      const double heading = random.range(0., 2. * kPi);
      stroke(canvas, {u, v, u + std::cos(heading) * length, v + std::sin(heading) * length, .0014, .0007, strength,
                      strength * .5});
    }
  }
}

void thumb_smudge(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  // A thumb pressed on the glass and dragged: broken ridges survive only where it first
  // touched, the rest is a greasy streak trailing behind it.
  struct Print final {
    double u, v, size, angle, phase, strength;
  };
  Nudge nudge(canvas);
  const std::array<Print, 3> prints{{{nudge(-.3, .45), nudge(-.18, .45), .46, nudge(.5, kPi), 1.2, .62},
                                     {nudge(.46, .45), nudge(.34, .45), .34, nudge(2.3, kPi), 3.1, .46},
                                     {nudge(-.58, .4), nudge(.56, .4), .26, nudge(-.9, kPi), 4.7, .34}}};
  canvas.each([&](double u, double v, double* out) {
    out[0] = .05 * fbm(u * 3., v * 3., s + 75u, 4);
    for (std::size_t i = 0; i < prints.size(); ++i) {
      const auto& print = prints[i];
      const double du = u - print.u;
      const double dv = v - print.v;
      const double c = std::cos(print.angle);
      const double sine = std::sin(print.angle);
      const double along = (du * c + dv * sine) / print.size;
      const double across = (-du * sine + dv * c) / print.size;
      if (along < -1.4 || along > 2.8 || std::abs(across) > 1.25) continue;
      const auto seed = s + std::uint32_t(76 + i * 7);
      const double warp = .42 * (fbm(along * 1.6 + 5., across * 1.6, seed, 4) - .5);
      const double outline = std::hypot(along, across * 1.2) + warp;
      const double ridges = std::hypot(along, (across - .12) * 1.15) + warp * .8 + .08 * along * across;
      const double line = std::pow(.5 + .5 * std::cos(2. * kPi * ridges * 15. + print.phase), 2.);
      // Skin touches in patches, and the drag wipes the forward half away.
      const double touched = smooth(.32, .56, fbm(along * 2.6, across * 2.6, seed + 11u, 3));
      const double kept = smooth(.45, -.25, along + .25 * (noise(across * 5., 2.5, seed + 2u) - .5));
      const double contact = smooth(1.02, .55, outline) * touched * kept;
      const double streaks = std::pow(noise(along * 1.7, across * 26., seed + 3u), 1.6) *
          smooth(.25, .6, noise(along * 2.1 + 9., across * 6., seed + 4u));
      const double grease = smooth(.22, .7, fbm(along * 2., across * 3.5 + 2., seed + 5u, 4));
      const double tail = smooth(-.5, .15, along) * smooth(2.7, .5, along) * smooth(1.2, .35, std::abs(across) + warp * .5);
      screen(out, print.strength * (contact * (.08 + .55 * line) + tail * (.1 * grease + .3 * streaks)));
    }
  });
}

void hairline_scratches(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .02 * fbm(u * 3., v * 3., s + 96u, 3); });
  Random random(s + 2404u);
  // Fine marks from wiping with a dusty cloth: mostly one way, some across it.
  const std::array<double, 4> directions{.35, .35, .55, 2.2};
  for (int i = 0; i < 620; ++i) {
    const double u = random.range(-1.2, 1.2);
    const double v = random.range(-1.2, 1.2);
    const auto direction = directions[std::size_t(random.next() * 3.999)];
    const double scatter = random.range(-.42, .42);
    const double length = log_range(random, .12, 1.1);
    const double bow = random.range(-.05, .05) * length;
    const double width = log_range(random, .0005, .0012);
    const double strength = log_range(random, .35, 1.);
    const double angle = direction + scatter;
    const double end_u = u + std::cos(angle) * length;
    const double end_v = v + std::sin(angle) * length;
    hairline(canvas, {u, v, (u + end_u) * .5 - std::sin(angle) * bow, (v + end_v) * .5 + std::cos(angle) * bow, end_u, end_v},
             width, strength, std::uint32_t(3000 + i));
  }
}

void deep_gouges(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .025 * fbm(u * 3., v * 3., s + 97u, 3); });
  Random random(s + 2505u);
  // A few heavy gouges: uneven width, chipped along the way, each with thin companions
  // where the same grit dragged beside it.
  for (int i = 0; i < 9; ++i) {
    Walk walk{random.signed_unit(), random.signed_unit(), random.range(0., 2. * kPi), 0.};
    const double length = log_range(random, .25, 1.2);
    const double width = log_range(random, .0022, .0058);
    const double strength = random.range(.65, 1.);
    const auto seed = std::uint32_t(100 + i);
    const int pieces = std::max(8, int(length / .012));
    const double step = length / pieces;
    for (int k = 0; k < pieces; ++k) {
      const double t = double(k) / pieces;
      const double from_u = walk.u;
      const double from_v = walk.v;
      step_walk(walk, random, step, .1);
      const double ends = smooth(0., .07, t) * smooth(1., .8, t);
      const double uneven = .35 + .95 * noise(t * length * 40., 0., seed);
      const double thick = width * uneven * ends + .0005;
      stroke(canvas, {from_u, from_v, walk.u, walk.v, thick, thick, strength * ends, strength * ends});
      const double chance = random.next();
      if (chance < .3) {
        const double side = random.signed_unit() * width * 2.2;
        const double radius = log_range(random, .0008, width * .8);
        const double chip = random.range(.5, 1.);
        speck(canvas, walk.u - std::sin(walk.heading) * side, walk.v + std::cos(walk.heading) * side, radius, chip, 0.);
      }
    }
    for (int companion = 0; companion < 3; ++companion) {
      const double offset = random.range(-.03, .03);
      const double start = walk.heading - kPi;
      const double reach = length * random.range(.25, .7);
      const double fine = random.range(.25, .6);
      const double from_u = walk.u - std::sin(start) * offset;
      const double from_v = walk.v + std::cos(start) * offset;
      const double to_u = from_u + std::cos(start) * reach;
      const double to_v = from_v + std::sin(start) * reach;
      hairline(canvas, {from_u, from_v, (from_u + to_u) * .5, (from_v + to_v) * .5, to_u, to_v}, .0008, fine,
               seed * 11u + std::uint32_t(companion));
    }
  }
  for (int i = 0; i < 260; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = log_range(random, .0009, .0042);
    const double strength = random.range(.3, .85);
    speck(canvas, u, v, radius, strength, 0.);
  }
}

void wipe_streaks(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  // Passes of a cloth across the glass, each leaving long parallel streaks and fibres.
  struct Pass final {
    double centre, slope, bend, width, strength;
    std::uint32_t seed;
  };
  Nudge nudge(canvas);
  const double tilt = nudge(0., .3);
  const std::array<Pass, 6> passes{{{nudge(-.72, .14), .12 + tilt, nudge(.1, .1), .24, .75, s + 120u},
                                    {nudge(-.28, .14), .08 + tilt, nudge(.16, .1), .27, 1., s + 123u},
                                    {nudge(.1, .14), .14 + tilt, nudge(.05, .1), .2, .65, s + 126u},
                                    {nudge(.42, .14), .06 + tilt, nudge(.18, .1), .3, .95, s + 129u},
                                    {nudge(.82, .14), .1 + tilt, nudge(-.1, .1), .22, .6, s + 132u},
                                    {nudge(-.05, .3), -.16 + tilt, nudge(.3, .1), .46, .35, s + 135u}}};
  canvas.each([&](double u, double v, double* out) {
    out[0] = .03 * fbm(u * 3., v * 3., s + 136u, 3);
    for (const auto& pass : passes) {
      const double dv = v - (pass.centre + pass.slope * u + pass.bend * u * u);
      const double across = std::abs(dv) / pass.width;
      if (across > 1.) continue;
      // Streak frequencies that do not repeat, and each streak fades in and out on its own.
      const double wander = 3. * fbm(u * .9, dv * 2.5, pass.seed, 2);
      const double wide = noise(u * .55 + 2., dv * 24. + wander, pass.seed + 1u);
      const double narrow = noise(u * .8 + 4., dv * 74. + wander * 2.4, pass.seed + 3u);
      const double streaks = std::pow(.55 * wide + .45 * narrow, 3.4) * 3.2;
      const double runs = smooth(.28, .62, noise(u * 1.5 + 6., dv * 16., pass.seed + 4u));
      const double fade = smooth(1., .45, across) * smooth(.18, .5, noise(u * 1.1 + 6., pass.centre * 9., pass.seed + 2u));
      const double film = .06 * fbm(u * 2.5, dv * 12., pass.seed + 5u, 3);
      screen(out, pass.strength * fade * (film + .32 * streaks * runs));
    }
  });
}

void breath_fog(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  Nudge nudge(canvas);
  const double cloud_u = nudge(.1, .3);
  const double cloud_v = nudge(.1, .3);
  canvas.each([=](double u, double v, double* out) {
    // Breath on cold glass: one soft cloud, thin at its edge, clear glass around it.
    const double cloud = std::hypot((u + cloud_u) / 1.02, (v - cloud_v) / .84) + .6 * (fbm(u * 1.5 + 3., v * 1.5, s + 137u, 5) - .5);
    const double fog = smooth(1.02, .42, cloud);
    const double billows = fbm(u * 4.5, v * 4.5 + 2., s + 138u, 4);
    const double grain = fbm(u * 85., v * 85., s + 139u, 2);
    out[0] = clamp01(fog * (.16 + .26 * billows + .1 * grain) + .012 * billows);
  });
}

void tight_swirls(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  struct Swirl final {
    double u, v, radius;
    std::uint32_t seed;
  };
  std::vector<Swirl> swirls;
  Random random(s + 2606u);
  for (std::uint32_t i = 0; i < 34; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = log_range(random, .12, .34);
    swirls.push_back({u, v, radius, s + 140u + i * 7u});
  }
  canvas.each([&](double u, double v, double* out) {
    out[0] = .04 * fbm(u * 2.5, v * 2.5, s + 141u, 4);
    for (const auto& swirl : swirls) {
      const double du = u - swirl.u;
      const double dv = v - swirl.v;
      if (std::abs(du) > swirl.radius || std::abs(dv) > swirl.radius) continue;
      const double r = std::hypot(du, dv);
      if (r > swirl.radius) continue;
      screen(out, .8 * swirl_streaks(r, std::atan2(dv, du) / (2. * kPi), swirl.radius, swirl.seed));
    }
  });
}

void pollen_clumps(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .025 * fbm(u * 3., v * 3., s + 142u, 3); });
  Random random(s + 2707u);
  // Sticky grains stuck together in loose clumps, each in a faint yellow-film halo.
  for (int clump = 0; clump < 46; ++clump) {
    const double cu = random.signed_unit();
    const double cv = random.signed_unit();
    const double reach = log_range(random, .016, .085);
    const double film = random.range(.04, .14);
    canvas.splat(cu, cv, reach * 2.2, [&](double du, double dv, double* out) {
      screen(out, film * std::exp(-(du * du + dv * dv) / (reach * reach)));
    });
    const int grains = int(reach * 2600.);
    for (int i = 0; i < grains; ++i) {
      const double angle = random.range(0., 2. * kPi);
      const double distance = reach * std::sqrt(-std::log(std::max(1e-6, random.next()))) * .7;
      const double radius = log_range(random, .0012, .0038);
      const double strength = random.range(.5, 1.);
      const double rim = random.next() < .08 ? .6 : 0.;
      speck(canvas, cu + std::cos(angle) * distance, cv + std::sin(angle) * distance, radius, strength, rim);
    }
  }
  for (int i = 0; i < 900; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = log_range(random, .001, .0024);
    const double strength = random.range(.3, .8);
    speck(canvas, u, v, radius, strength, 0.);
  }
}

void stray_hairs(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .02 * fbm(u * 3., v * 3., s + 143u, 3); });
  Random random(s + 2808u);
  // A few long hairs resting on the glass, slightly out of focus: a soft halo around a
  // thin core, thinning towards the tip.
  for (int i = 0; i < 10; ++i) {
    Walk walk{random.signed_unit(), random.signed_unit(), random.range(0., 2. * kPi), random.range(-1.6, 1.6)};
    const double length = log_range(random, .35, 1.7);
    const double width = random.range(.0012, .0024);
    const double strength = random.range(.55, 1.);
    const int pieces = std::max(10, int(length / .012));
    const double step = length / pieces;
    for (int k = 0; k < pieces; ++k) {
      const double t = double(k) / pieces;
      const double from_u = walk.u;
      const double from_v = walk.v;
      step_walk(walk, random, step, .55);
      const double ends = smooth(0., .05, t) * smooth(1., .75, t);
      const double thick = width * (.45 + .55 * (1. - t));
      stroke(canvas, {from_u, from_v, walk.u, walk.v, thick * 3.2, thick * 3.2, strength * ends * .2, strength * ends * .2});
      stroke(canvas, {from_u, from_v, walk.u, walk.v, thick, thick, strength * ends, strength * ends});
    }
  }
  for (int i = 0; i < 140; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = log_range(random, .001, .003);
    const double strength = random.range(.3, .7);
    speck(canvas, u, v, radius, strength, 0.);
  }
}

void oil_slick(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) {
    // Thick patches of oil: faint, uneven bands from the thinning film, a slightly
    // brighter drying edge, and a fine mottle over all of it.
    const double warp = fbm(u * 2.4 + 4., v * 2.4, s + 144u, 4);
    const double level = fbm(u * .95 + 3. + warp * .55, v * .95 - 1. + warp * .3, s + 145u, 4);
    const double pool = smooth(.46, .62, level);
    const double bands = std::pow(.5 + .5 * std::cos(2. * kPi * level * 13. + warp * 5.), 2.);
    const double faded = smooth(.3, .62, fbm(u * 1.9 - 2., v * 1.9 + 5., s + 152u, 3));
    const double edge = std::exp(-std::pow((level - .47) / .011, 2.)) * faded;
    const double mottle = fbm(u * 18., v * 18., s + 146u, 3);
    out[0] = clamp01(pool * (.11 + .17 * bands * faded) * (.6 + .7 * mottle) + .13 * edge + .015 * mottle);
  });
}

void peeling_coating(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  const double edge_width = std::max(.004, canvas.px() * 1.4);
  canvas.each([&](double u, double v, double* out) {
    // Small flakes of coating lift near the rim; their torn edges catch a little light.
    const double rim = smooth(.5, 1.3, std::hypot(u, v));
    const double jag = .05 * (fbm(u * 38., v * 38., s + 147u, 3) - .5);
    const double level = fbm(u * 5.2 + 6., v * 5.2, s + 148u, 4) * .72 + .28 * fbm(u * 1.3, v * 1.3 + 3., s + 153u, 3) + .14 * rim + jag;
    const double threshold = .63;
    const double lifted = smooth(threshold - edge_width, threshold + edge_width, level);
    const double torn = std::exp(-std::pow((level - threshold) / (edge_width * 1.5), 2.)) *
        smooth(.3, .65, noise(u * 9., v * 9., s + 154u));
    // Fine crazing in the still-attached coating around each flake.
    const auto craze = cells(u * 54., v * 54., s + 149u);
    const double crazing = smooth(.05, 0., craze.second - craze.nearest) * smooth(.53, .62, level) * (1. - lifted);
    // A flake is thinnest at its torn edge, so it scatters most there and fades inward.
    const double thins = std::exp(-std::max(0., level - threshold) / .035);
    const double inside = (.03 + .3 * thins) * (.45 + 1.1 * fbm(u * 16., v * 16., s + 150u, 3));
    out[0] = clamp01(lifted * inside + .3 * torn + .16 * crazing + .012 * fbm(u * 4., v * 4., s + 155u, 3));
  });
}

void lens_fungus(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .02 * fbm(u * 3., v * 3., s + 151u, 3); });
  Random random(s + 2909u);
  // Colonies spreading from a dense hub in fine, forking threads, as fungus grows
  // between the elements of a badly stored lens.
  for (int colony = 0; colony < 8; ++colony) {
    const double u = random.range(-.95, .95);
    const double v = random.range(-.95, .95);
    const double reach = log_range(random, .16, .62);
    const int threads = int(random.range(11., 20.));
    const double haze = random.range(.06, .16);
    canvas.splat(u, v, reach * 1.3, [&](double du, double dv, double* out) {
      const double r = std::hypot(du, dv) / reach;
      screen(out, haze * std::exp(-r * r * 5.));
    });
    for (int thread = 0; thread < threads; ++thread) {
      const double heading = random.range(0., 2. * kPi);
      const double uneven = random.range(.45, 1.2);
      const double strength = random.range(.45, .95);
      grow_thread(canvas, random, {u, v, heading, 0.}, reach * uneven, .0019, strength, 3);
    }
    for (int i = 0; i < 60; ++i) {
      const double angle = random.range(0., 2. * kPi);
      const double distance = reach * .16 * random.next();
      const double radius = log_range(random, .0009, .003);
      const double strength = random.range(.4, .9);
      speck(canvas, u + std::cos(angle) * distance, v + std::sin(angle) * distance, radius, strength, 0.);
    }
  }
}
} // namespace vecto::core::lens_flare_texture
