#include "lens_flare_texture_marks.hpp"

#include <cmath>

// The built-in lens-surface textures (LF-5): original procedural drawings of what
// collects on a front lens element (dust, prints, scratches, smears,
// condensation, cleaning swirls, pollen, lint, oil, dried water spots, worn coating).
// The canvas's variant picks another arrangement of the same surface.
// Values are the mask, 0 clean .. 1 fully dirty; layers combine like light (screen).
// Sizes are fractions of the texture, so a thumbnail shows the same surface; specks
// smaller than a pixel keep their energy as a pixel-sized dot.
namespace vecto::core::lens_flare_texture {
namespace {
void dusty(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .05 * fbm(u * 2.5, v * 2.5, s + 3u, 4); });
  Random random(s + 101u);
  // Fine specks, gathered where the surface is less clean.
  for (int i = 0; i < 2600; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double accept = random.next();
    const double radius = log_range(random, .0011, .004);
    const double strength = random.range(.35, 1.);
    if (accept > .35 + .9 * fbm(u * 2. + 7., v * 2., s + 4u, 3)) continue;
    dust_grain(canvas, u, v, radius, strength, random);
  }
  dust_fibres(canvas, random, 8);
  // Out-of-focus dust: faint soft blurs.
  for (int i = 0; i < 160; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = log_range(random, .006, .028);
    const double strength = random.range(.08, .22);
    dust_blur(canvas, u, v, radius, strength);
  }
  // A few large faint blotches.
  for (int i = 0; i < 12; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = random.range(.05, .14);
    const double strength = random.range(.06, .14);
    canvas.splat(u, v, radius * 2., [&](double du, double dv, double* out) {
      screen(out, strength * std::exp(-(du * du + dv * dv) / (radius * radius)));
    });
  }
}

void fingerprinted(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  struct Print final {
    double u, v, a, b, angle, phase, strength;
  };
  std::vector<Print> prints;
  Random random(s + 202u);
  for (int i = 0; i < 6; ++i)
    prints.push_back({random.range(-.65, .65), random.range(-.65, .65), random.range(.2, .3), random.range(.28, .42),
                      random.range(0., kPi), random.range(0., 6.), random.range(.4, .7)});
  canvas.each([&](double u, double v, double* out) {
    out[0] = .06 * fbm(u * 3., v * 3., s + 21u, 4);
    for (std::size_t i = 0; i < prints.size(); ++i) {
      const auto& print = prints[i];
      const double du = u - print.u;
      const double dv = v - print.v;
      if (std::abs(du) > print.b * 1.3 || std::abs(dv) > print.b * 1.3) continue;
      const double c = std::cos(print.angle);
      const double sine = std::sin(print.angle);
      const double x = (du * c + dv * sine) / print.a;
      const double y = (-du * sine + dv * c) / print.b;
      const auto seed = std::uint32_t(30 + i);
      const double warp = .35 * (fbm(x * 1.5 + 5., y * 1.5, seed, 3) - .5);
      // Loops around a core slightly below the centre (an arch-and-loop print).
      const double ridges = std::hypot(x, (y - .15) * 1.15) + warp + .08 * x * y;
      const double line = std::pow(.5 + .5 * std::cos(2. * kPi * ridges * 16. + print.phase), 2.);
      const double shape = std::hypot(x, y) + .25 * (fbm(x * 2. - 3., y * 2. + 1., seed + 7u, 3) - .5);
      const double patch = smooth(1., .55, shape) * smooth(.28, .5, fbm(x * 2.2, y * 2.2, seed + 11u, 3));
      screen(out, print.strength * patch * (.3 + .7 * line));
    }
  });
}

void scratched(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .03 * fbm(u * 3., v * 3., s + 5u, 3); });
  Random random(s + 303u);
  for (int i = 0; i < 90; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double angle = random.range(0., kPi);
    const double length = log_range(random, .05, .55);
    const double bend = random.range(-.08, .08) * length;
    const double eu = u + std::cos(angle) * length;
    const double ev = v + std::sin(angle) * length;
    const std::array<double, 6> curve{u, v, (u + eu) * .5 - std::sin(angle) * bend, (v + ev) * .5 + std::cos(angle) * bend,
                                      eu, ev};
    const double width = log_range(random, .0007, .0018);
    const double strength = random.range(.35, .9);
    hairline(canvas, curve, width, std::min(1., strength * 1.3), std::uint32_t(400 + i));
  }
  // A few long arcs from cleaning.
  for (int i = 0; i < 6; ++i) {
    const double cu = random.range(-1.2, 1.2);
    const double cv = random.range(-1.2, 1.2);
    const double radius = random.range(.4, 1.);
    const double start = random.range(0., 2. * kPi);
    const double span = random.range(.3, .8);
    const auto point = [&](double t) {
      return std::array<double, 2>{cu + radius * std::cos(start + span * t), cv + radius * std::sin(start + span * t)};
    };
    const auto a = point(0.);
    const auto m = point(.5);
    const auto b = point(1.);
    // The quadratic control point that passes the curve through the arc's midpoint.
    const std::array<double, 6> curve{a[0], a[1], 2. * m[0] - .5 * (a[0] + b[0]), 2. * m[1] - .5 * (a[1] + b[1]), b[0],
                                      b[1]};
    const double strength = random.range(.3, .6);
    hairline(canvas, curve, .0009, strength, std::uint32_t(600 + i));
  }
  for (int i = 0; i < 350; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = log_range(random, .001, .0035);
    const double strength = random.range(.3, .8);
    speck(canvas, u, v, radius, strength, 0.);
  }
}

struct SmearStroke final {
  std::vector<std::array<double, 2>> points;
  double width, strength;
  std::uint32_t seed;
  double left, top, right, bottom;
};

// Greasy wipe smears: soft curved strokes with streaks along their direction.
void smeared(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  std::vector<SmearStroke> strokes;
  Random random(s + 404u);
  for (int i = 0; i < 8; ++i) {
    SmearStroke stroke{{}, random.range(.1, .24), random.range(.25, .5), std::uint32_t(700 + i), 9., 9., -9., -9.};
    double u = random.range(-.9, .9);
    double v = random.range(-.9, .9);
    double heading = random.range(0., 2. * kPi);
    const double turn = random.range(-1.6, 1.6);
    const double length = random.range(.4, 1.1);
    for (int k = 0; k <= 24; ++k) {
      stroke.points.push_back({u, v});
      stroke.left = std::min(stroke.left, u);
      stroke.top = std::min(stroke.top, v);
      stroke.right = std::max(stroke.right, u);
      stroke.bottom = std::max(stroke.bottom, v);
      u += std::cos(heading) * length / 24.;
      v += std::sin(heading) * length / 24.;
      heading += turn / 24.;
    }
    strokes.push_back(std::move(stroke));
  }
  canvas.each([&](double u, double v, double* out) {
    // A greasy film under the strokes.
    out[0] = .12 * smooth(.4, .75, fbm(u * 1.8, v * 1.8, s + 8u, 5));
    for (const auto& stroke : strokes) {
      const double reach = stroke.width * 1.2;
      if (u < stroke.left - reach || u > stroke.right + reach || v < stroke.top - reach || v > stroke.bottom + reach)
        continue;
      double best = 9.;
      double along = 0.;
      double lateral = 0.;
      for (std::size_t k = 0; k + 1 < stroke.points.size(); ++k) {
        const auto& a = stroke.points[k];
        const auto& b = stroke.points[k + 1];
        const double d = segment_distance(u, v, a[0], a[1], b[0], b[1]);
        if (d >= best) continue;
        best = d;
        const double dx = b[0] - a[0];
        const double dy = b[1] - a[1];
        const double segment = std::hypot(dx, dy);
        lateral = ((u - a[0]) * -dy + (v - a[1]) * dx) / segment;
        along = (k + clamp01(((u - a[0]) * dx + (v - a[1]) * dy) / (segment * segment))) / 24.;
      }
      if (best > stroke.width) continue;
      // Wider and fainter in places along the wipe; fine streaks run along it.
      const double swell = .65 + .35 * noise(along * 5., 1.5, stroke.seed + 5u);
      const double across = lateral / (stroke.width * swell);
      const double body = std::pow(clamp01(1. - across * across), 1.6);
      const double streaks = .55 + .45 * fbm(across * 7. + 2., along * 2.5, stroke.seed, 4);
      const double ends = smooth(0., .3, along) * smooth(1., .55, along);
      const double blotch = .6 + .6 * fbm(u * 4., v * 4., stroke.seed + 9u, 3);
      screen(out, stroke.strength * body * streaks * ends * blotch);
    }
  });
}

void fogged(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  // A finger wiped across it, in a different place for each seed.
  Nudge nudge(canvas);
  const double wipe_bow = nudge(.25, .2);
  const double wipe_phase = nudge(0., 3.);
  const double wipe_height = nudge(.1, .55);
  canvas.each([=](double u, double v, double* out) {
    const double fog = smooth(.32, .72, fbm(u * 1.6 + 2., v * 1.6, s + 9u, 5));
    // Condensation: a dense field of tiny droplets.
    const auto droplets = cells(u * 240., v * 240., s + 10u);
    const double dot = smooth(.5, .1, droplets.nearest) * (.5 + .5 * hash(std::uint32_t(u * 240. + 1000.),
                                                                          std::uint32_t(v * 240. + 1000.), s + 11u));
    const double wipe = std::abs(v - wipe_bow * std::sin(u * 2.2 + wipe_phase) - wipe_height);
    const double wiped = smooth(.03, .09, wipe);
    out[0] = fog * wiped * (.32 + .22 * dot) + .04 * fbm(u * 6., v * 6., s + 12u, 3);
  });
}

void swirl_cleaned(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  struct Swirl final {
    double u, v, radius;
    std::uint32_t seed;
  };
  Nudge nudge(canvas);
  const std::array<Swirl, 4> swirls{{{nudge(-.35, .4), nudge(-.2, .4), .75, s + 11u},
                                     {nudge(.45, .4), nudge(.3, .4), .6, s + 12u},
                                     {nudge(.1, .4), nudge(.6, .4), .45, s + 13u},
                                     {nudge(.6, .4), nudge(-.55, .4), .4, s + 14u}}};
  canvas.each([&](double u, double v, double* out) {
    out[0] = .06 * fbm(u * 2.5, v * 2.5, s + 15u, 4);
    for (const auto& swirl : swirls) {
      const double r = std::hypot(u - swirl.u, v - swirl.v);
      if (r > swirl.radius) continue;
      const double turn = std::atan2(v - swirl.v, u - swirl.u) / (2. * kPi);
      screen(out, .9 * swirl_streaks(r, turn, swirl.radius, swirl.seed));
    }
  });
}

void pollen(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .03 * fbm(u * 3., v * 3., s + 16u, 3); });
  Random random(s + 606u);
  for (int i = 0; i < 9000; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double accept = random.next();
    const double radius = log_range(random, .0012, .003);
    const double strength = random.range(.5, 1.);
    if (accept > smooth(.3, .65, fbm(u * 3. + 1., v * 3. - 2., s + 17u, 3))) continue;
    dust_grain(canvas, u, v, radius, strength, random);
  }
  for (int i = 0; i < 70; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = random.range(.005, .011);
    const double strength = random.range(.15, .35);
    dust_blur(canvas, u, v, radius, strength);
  }
}

// Fibres: random walks of thin hairlines with a few fuzzy clumps.
void lint_fibres(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .03 * fbm(u * 3., v * 3., s + 18u, 3); });
  Random random(s + 707u);
  const auto fibre = [&](double u, double v, double length, double width, double strength, std::uint32_t seed) {
    double heading = random.range(0., 2. * kPi);
    const int pieces = 6;
    for (int k = 0; k < pieces; ++k) {
      const double step = length / pieces;
      const double turn = random.range(-.9, .9);
      const double eu = u + std::cos(heading + turn * .5) * step;
      const double ev = v + std::sin(heading + turn * .5) * step;
      const std::array<double, 6> curve{u, v, u + std::cos(heading) * step * .5, v + std::sin(heading) * step * .5, eu,
                                        ev};
      hairline(canvas, curve, width, strength, seed + std::uint32_t(k));
      heading += turn;
      u = eu;
      v = ev;
    }
  };
  // Every random value is drawn into a local first: argument evaluation order is
  // unspecified, and the textures must be the same on every compiler.
  for (int i = 0; i < 45; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double length = random.range(.05, .28);
    const double width = log_range(random, .0009, .002);
    const double strength = random.range(.6, 1.);
    fibre(u, v, length, width, strength, std::uint32_t(800 + i * 8));
  }
  for (int clump = 0; clump < 3; ++clump) {
    const double cu = random.range(-.7, .7);
    const double cv = random.range(-.7, .7);
    for (int i = 0; i < 14; ++i) {
      const double u = cu + random.range(-.02, .02);
      const double v = cv + random.range(-.02, .02);
      const double length = random.range(.02, .07);
      const double strength = random.range(.3, .7);
      fibre(u, v, length, .0007, strength, std::uint32_t(1200 + clump * 200 + i * 8));
    }
  }
  for (int i = 0; i < 220; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = log_range(random, .001, .003);
    const double strength = random.range(.3, .7);
    speck(canvas, u, v, radius, strength, 0.);
  }
}

void oily_film(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) {
    // Oil pools with soft edges, drying rings along their outlines and a fine mottle.
    const double f = fbm(u * 2.2 + 3., v * 2.2 - 1., s + 19u, 5);
    const double pools = smooth(.42, .7, f);
    const double rings = std::exp(-std::pow((f - .5) / .03, 2.)) + .5 * std::exp(-std::pow((f - .6) / .025, 2.));
    const double mottle = fbm(u * 16., v * 16., s + 22u, 3);
    out[0] = clamp01(pools * (.16 + .22 * mottle) + .18 * rings * (.5 + .5 * mottle));
  });
}

void water_spots(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) { out[0] = .03 * fbm(u * 3., v * 3., s + 23u, 3); });
  Random random(s + 808u);
  for (int i = 0; i < 130; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double radius = log_range(random, .006, .055);
    const double strength = random.range(.4, .9);
    const auto seed = std::uint32_t(900 + i);
    canvas.splat(u, v, radius * 1.4, [&](double du, double dv, double* out) {
      const double angle = std::atan2(dv, du);
      // Dried minerals gather at the edge of an irregular drop outline.
      const double outline = radius * (1. + .14 * (noise(angle * 2.5, 0., seed, 0) - .5) +
                                       .06 * std::sin(angle * 3. + radius * 100.));
      const double d = std::hypot(du, dv) / outline;
      const double ring = std::exp(-(d - 1.) * (d - 1.) / .006);
      const double film = .12 * smooth(1.02, .9, d);
      screen(out, strength * (ring + film));
    });
  }
}

void worn_coating(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  canvas.each([s](double u, double v, double* out) {
    // Wear concentrates towards the rim, where the lens is held and cleaned.
    const double rim = smooth(.55, 1.3, std::hypot(u, v));
    const double patches = smooth(.42, .62, fbm(u * 3. + 4., v * 3., s + 24u, 5)) * (.35 + .65 * rim);
    const auto c = cells(u * 26., v * 26., s + 25u);
    const double crack = smooth(.05, 0., c.second - c.nearest);
    // Rub marks run around the lens, as it is wiped in circles.
    const double r = std::hypot(u, v);
    const double turn = std::atan2(v, u) / (2. * kPi);
    const double rubbed = std::pow(noise(turn * 5., r * 120. + 4. * noise(turn * 4., r, s + 27u, 4), s + 26u, 5), 4.) *
        smooth(.4, .7, noise(turn * 12., r * 6., s + 28u, 12)) * rim;
    out[0] = clamp01(.3 * patches + .6 * crack * patches + .35 * rubbed);
  });
}
} // namespace

void draw_surface_texture(LensFlareSurface surface, Canvas& canvas) {
  switch (surface) {
    case LensFlareSurface::dusty: dusty(canvas); return;
    case LensFlareSurface::fine_dust: fine_dust(canvas); return;
    case LensFlareSurface::heavy_dust: heavy_dust(canvas); return;
    case LensFlareSurface::fingerprinted: fingerprinted(canvas); return;
    case LensFlareSurface::thumb_smudge: thumb_smudge(canvas); return;
    case LensFlareSurface::scratched: scratched(canvas); return;
    case LensFlareSurface::hairline_scratches: hairline_scratches(canvas); return;
    case LensFlareSurface::deep_gouges: deep_gouges(canvas); return;
    case LensFlareSurface::smeared: smeared(canvas); return;
    case LensFlareSurface::wipe_streaks: wipe_streaks(canvas); return;
    case LensFlareSurface::fogged: fogged(canvas); return;
    case LensFlareSurface::breath_fog: breath_fog(canvas); return;
    case LensFlareSurface::swirl_cleaned: swirl_cleaned(canvas); return;
    case LensFlareSurface::tight_swirls: tight_swirls(canvas); return;
    case LensFlareSurface::pollen: pollen(canvas); return;
    case LensFlareSurface::pollen_clumps: pollen_clumps(canvas); return;
    case LensFlareSurface::lint_fibres: lint_fibres(canvas); return;
    case LensFlareSurface::stray_hairs: stray_hairs(canvas); return;
    case LensFlareSurface::oily_film: oily_film(canvas); return;
    case LensFlareSurface::oil_slick: oil_slick(canvas); return;
    case LensFlareSurface::worn_coating: worn_coating(canvas); return;
    case LensFlareSurface::peeling_coating: peeling_coating(canvas); return;
    case LensFlareSurface::lens_fungus: lens_fungus(canvas); return;
    case LensFlareSurface::water_spots: water_spots(canvas); return;
    case LensFlareSurface::frost_ferns: frost_ferns(canvas); return;
    case LensFlareSurface::hoarfrost: hoarfrost(canvas); return;
    case LensFlareSurface::cracked_ice: cracked_ice(canvas); return;
    case LensFlareSurface::frozen_over: frozen_over(canvas); return;
  }
}
} // namespace vecto::core::lens_flare_texture
