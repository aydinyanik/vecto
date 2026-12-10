#include "lens_flare_texture_canvas.hpp"

#include <cmath>

// The built-in optical textures (LF-5), each an original procedural drawing of an
// optical phenomenon: aperture shapes (irises) and defocused discs (bokeh) as a lens
// reflects them, diffraction spikes and starbursts, spectral rings, caustics, streaks,
// light leaks and glints. Every value is linear radiance; the encoder scales the
// brightest channel to 1. Shapes fade out well inside the square, so the GPU's clamped
// sampling never shows an edge.
namespace vecto::core::lens_flare_texture {
namespace {
// Per-channel scale of chromatic dispersion: red spreads further than blue.
constexpr std::array<double, 3> kDispersion{1.06, 1., .94};
// A smaller dispersion for aperture edges: `amount` of the channel's radius.
double fringe(int channel, double amount) noexcept {
  return 1. + amount * (kDispersion[std::size_t(channel)] - 1.) / .06;
}

void add(double* out, double r, double g, double b) noexcept {
  out[0] += r;
  out[1] += g;
  out[2] += b;
}

// Soft square vignette that takes every texture to zero before the edge.
void window(Canvas& canvas) {
  canvas.each([](double u, double v, double* out) {
    const double w = smooth(1., .9, std::max(std::abs(u), std::abs(v))) * smooth(1.08, .92, std::hypot(u, v));
    for (int c = 0; c < 3; ++c) out[c] *= w;
  });
}

double angle_difference(double a, double b) noexcept {
  double d = std::fmod(a - b, 2. * kPi);
  if (d > kPi) d -= 2. * kPi;
  if (d < -kPi) d += 2. * kPi;
  return d;
}

// A defocused aperture: the body `fill` with a slightly brighter outer zone and a bright
// rim of `rim` over `rim_width`, antialiased by `px`; `s` is the radius over the edge
// radius at this angle (1 on the edge).
double aperture(double s, double px, double fill, double rim, double rim_width) noexcept {
  const double inside = smooth(1. + px, 1. - px, s);
  const double outer = 1. - s;
  const double ring = rim * std::exp(-(outer * outer) / (rim_width * rim_width));
  return inside * (fill * (.82 + .18 * s * s) + ring);
}

struct Iris final {
  int blades{};
  double rotation{}, curve{}, fill{.24}, rim{.75}, rim_width{.05}, scale{.82};
};

// Irises and plain bokeh: the aperture shape per channel (red slightly larger, blue
// smaller, for a coloured fringe), with a faint coating texture over the body.
void draw_iris(Canvas& canvas, const Iris& iris, std::uint32_t seed) {
  const double px = canvas.px() * 1.5;
  canvas.each([&](double u, double v, double* out) {
    const double r = std::hypot(u, v);
    const double a = std::atan2(v, u);
    const double edge = aperture_edge(a, iris.blades, iris.rotation, iris.curve) * iris.scale;
    // A faint coating texture and a gentle brightening towards one side of the body.
    const double coating = (.88 + .24 * fbm(u * 5. + 3., v * 5. - 1., seed, 3)) * (1. + .18 * (u - v) / iris.scale);
    for (int c = 0; c < 3; ++c) {
      const double s = r / (edge * fringe(c, .012));
      out[c] += aperture(s, px / edge, iris.fill * coating, iris.rim, iris.rim_width);
    }
  });
}

void draw_onion(Canvas& canvas) {
  const double px = canvas.px() * 1.5;
  canvas.each([&](double u, double v, double* out) {
    const double r = std::hypot(u, v) / .8;
    // Aspherical lens elements leave concentric ripples that grow towards the rim.
    const double ripple = 1. + .2 * std::sin(r * 46.) * smooth(.15, .95, r) + .08 * std::sin(r * 17. + 1.);
    for (int c = 0; c < 3; ++c) {
      const double s = r / fringe(c, .015);
      out[c] += aperture(s, px / .8, .4 * ripple, .7, .04);
    }
  });
}

void draw_soap_bubble(Canvas& canvas) {
  const double px = canvas.px() * 1.5;
  canvas.each([&](double u, double v, double* out) {
    const double r = std::hypot(u, v) / .8;
    for (int c = 0; c < 3; ++c) {
      const double s = r / fringe(c, .015);
      const double inside = smooth(1. + px, 1. - px, s);
      // Over-corrected spherical aberration: a dark centre and a hard, brilliant rim.
      const double body = .06 + .5 * std::pow(s, 6.);
      const double outer = 1. - s;
      out[c] += inside * (body + 1.1 * std::exp(-(outer * outer) / (.028 * .028)));
    }
  });
}

void draw_cats_eye(Canvas& canvas) {
  const double px = canvas.px() * 1.5;
  canvas.each([&](double u, double v, double* out) {
    // Mechanical vignetting: the disc clipped by the lens barrel, a second offset circle.
    const double r = std::hypot(u + .12, v) / .8;
    const double clip = std::hypot(u - .38, v) / 1.02;
    for (int c = 0; c < 3; ++c) {
      const double k = fringe(c, .015);
      const double s = r / k;
      const double t = clip / k;
      const double inside = smooth(1. + px, 1. - px, s) * smooth(1. + px, 1. - px, t);
      const double rim = .8 * std::exp(-((1. - s) * (1. - s)) / .0016) + .65 * std::exp(-((1. - t) * (1. - t)) / .0016);
      out[c] += inside * (.34 * (.8 + .2 * s * s) + rim);
    }
  });
}

void draw_dusty_bokeh(Canvas& canvas) {
  const double px = canvas.px() * 1.5;
  Random random(17);
  struct Spot final {
    double u, v, radius, strength;
    bool ring;
  };
  std::vector<Spot> spots;
  for (int i = 0; i < 26; ++i) {
    const double angle = random.range(0., 2. * kPi);
    const double distance = .72 * std::sqrt(random.next());
    spots.push_back({distance * std::cos(angle), distance * std::sin(angle), random.range(.01, .05),
                     random.range(.3, .8), i % 6 == 0});
  }
  canvas.each([&](double u, double v, double* out) {
    const double r = std::hypot(u, v) / .8;
    double shadow = 0;
    double rings = 0;
    for (const auto& spot : spots) {
      const double d = std::hypot(u - spot.u, v - spot.v) / spot.radius;
      if (spot.ring) {
        rings += spot.strength * std::exp(-(d - 1.) * (d - 1.) * 18.) * .5;
      } else {
        shadow += spot.strength * smooth(1.2, .4, d);
      }
    }
    const double fill = .38 * (1. - std::min(shadow, .85)) + rings * .4;
    for (int c = 0; c < 3; ++c) out[c] += aperture(r / fringe(c, .015), px / .8, fill, .75, .04);
  });
}

void draw_mirror_ring(Canvas& canvas) {
  const double px = canvas.px() * 1.5;
  canvas.each([&](double u, double v, double* out) {
    // A catadioptric lens: the central mirror obstruction leaves a bright donut.
    const double r = std::hypot(u, v) / .8;
    for (int c = 0; c < 3; ++c) {
      const double s = r / fringe(c, .015);
      const double outer = smooth(1. + px, 1. - px, s);
      const double inner = smooth(.46 - px, .46 + px, s);
      const double rims = .9 * std::exp(-((1. - s) * (1. - s)) / .0012) + .7 * std::exp(-((s - .46) * (s - .46)) / .0012);
      out[c] += outer * inner * (.42 + rims);
    }
  });
}

// A fan of streaks either side of the centre within a narrow wedge, warm towards the tips.
void draw_streak_fan(Canvas& canvas) {
  struct Ray final {
    double angle, length, strength;
  };
  std::vector<Ray> rays;
  Random random(23);
  for (int k = 0; k < 30; ++k) {
    const double side = k % 2 == 0 ? 0. : kPi;
    rays.push_back({side + random.range(-.42, .42), random.range(.25, .85), random.range(.3, 1.)});
  }
  const double px = canvas.px();
  canvas.each([&](double u, double v, double* out) {
    const double r = std::hypot(u, v);
    const double a = std::atan2(v, u);
    double sum = 0;
    for (const auto& ray : rays) {
      const double d = angle_difference(a, ray.angle);
      if (std::abs(d) > kPi * .5 || r > ray.length) continue;
      const double across = r * std::sin(std::abs(d));
      const double width = .003 + .006 * r + px * .6;
      sum += ray.strength * std::exp(-(across * across) / (width * width)) * std::pow(1. - r / ray.length, 1.3);
    }
    const double tip = smooth(.05, .6, r);
    const double core = std::exp(-(r * r) / .0015) + .25 * std::exp(-r / .08);
    add(out, .7 * sum + core, .7 * sum * (1. - .25 * tip) + core, .7 * sum * (1. - .55 * tip) + core);
  });
}

// A caustic: parallel light reflected inside a curved lens barrel; the reflected rays
// bunch into a bright cusp (a nephroid) with faint dispersion between the rays.
void draw_caustic_fan(Canvas& canvas) {
  const double px = canvas.px();
  const double mirror = .9;
  for (int ray = 0; ray < 420; ++ray) {
    const double h = -.98 + 1.96 * (ray + .5) / 420.;
    // Incoming horizontally from the left, hitting the right half of the mirror circle.
    const double hit_u = std::sqrt(1. - h * h) * mirror;
    const double hit_v = h * mirror;
    const double normal_u = hit_u / mirror;
    const double normal_v = hit_v / mirror;
    const double dot = normal_u;  // incoming direction (1, 0)
    const double out_u = 1. - 2. * dot * normal_u;
    const double out_v = -2. * dot * normal_v;
    const auto colour = spectrum(.5 + .45 * h);
    const double step = px * .6;
    for (double t = 0; t < 1.5; t += step) {
      const double cu = hit_u + out_u * t;
      const double cv = hit_v + out_v * t;
      if (std::abs(cu) > 1. || std::abs(cv) > 1.) break;
      const double fade = std::exp(-t * 1.4) * .012;
      canvas.splat(cu, cv, px * 1.6, [&](double du, double dv, double* out) {
        const double w = fade * std::exp(-(du * du + dv * dv) / (px * px * .8));
        add(out, w * (.6 + .4 * colour.r), w * (.6 + .4 * colour.g), w * (.6 + .4 * colour.b));
      });
    }
  }
}

// A film light leak: warm blobs that run from deep red through orange to a pale gold
// core, broken up by low-frequency texture.
void draw_light_leak(Canvas& canvas) {
  struct Blob final {
    double u, v, radius, weight;
  };
  const std::array<Blob, 5> blobs{{{-.25, .05, .4, 1.}, {.1, -.15, .3, .7}, {-.4, -.3, .25, .5},
                                   {.25, .3, .22, .35}, {-.1, .35, .2, .4}}};
  canvas.each([&](double u, double v, double* out) {
    double field = 0;
    for (const auto& blob : blobs) {
      const double d = std::hypot(u - blob.u, v - blob.v) / blob.radius;
      field += blob.weight * std::exp(-d * d);
    }
    field *= .7 + .55 * fbm(u * 2.2 + 4., v * 2.2 - 3., 91u, 4);
    field *= smooth(.95, .3, std::hypot(u, v));
    const double heat = clamp01(field);
    // Deep red at the thin edge, orange, then gold where the leak is strongest.
    const double r = 1.;
    const double g = .12 + .75 * std::pow(heat, 1.2);
    const double b = .04 + .45 * std::pow(heat, 2.5);
    add(out, field * r, field * g, field * b);
  });
}

// A prism leak: a soft diagonal band dispersed into its spectrum across the band.
void draw_prism_leak(Canvas& canvas) {
  const double c = std::cos(.55);
  const double s = std::sin(.55);
  canvas.each([&](double u, double v, double* out) {
    const double along = u * c + v * s;
    const double across = -u * s + v * c + .08 * std::sin(along * 3.);
    const double band = std::exp(-(across * across) / .045) * std::exp(-(along * along) / .4);
    const double streaks = .7 + .5 * fbm(along * 1.5 + 2., across * 14., 33u, 3);
    const auto colour = spectrum(.5 + across * 1.7);
    const double value = band * streaks;
    add(out, value * (.25 + .75 * colour.r), value * (.25 + .75 * colour.g), value * (.25 + .75 * colour.b));
  });
}

// Spectral rings: radius `radius`, half width `width`, red outside.
void draw_rainbow(Canvas& canvas, double radius, double width, double glow) {
  canvas.each([&](double u, double v, double* out) {
    const double r = std::hypot(u, v);
    const double t = (r - radius) / width;
    double value = std::exp(-t * t * 2.4);
    const double inner = glow * std::exp(-r * r / (radius * radius * .5));
    value *= .85 + .15 * noise((std::atan2(v, u) / (2. * kPi) + .5) * 8., 1.5, 12u, 8);
    const auto colour = spectrum(.5 - .5 * t);
    const double white = .2;
    add(out, value * mix(colour.r, 1., white) + inner, value * mix(colour.g, 1., white) + inner,
        value * mix(colour.b, 1., white) + inner);
  });
}

// A chromatic orb: a soft disc whose colours separate at its edge (red outside), with
// a lighter rim and an off-centre highlight.
void draw_chromatic_orb(Canvas& canvas) {
  canvas.each([&](double u, double v, double* out) {
    const double r = std::hypot(u, v);
    const std::array<double, 3> radius{.8, .775, .75};
    for (int c = 0; c < 3; ++c) {
      const double s = r / radius[std::size_t(c)];
      const double body = smooth(1.06, .7, s) * (.22 + .45 * s * s);
      const double highlight = .25 * std::exp(-(std::pow(u + .22, 2.) + std::pow(v + .2, 2.)) / .03);
      out[c] += body + highlight * smooth(1., .6, s);
    }
  });
}
} // namespace

void draw_optical_texture(std::size_t index, Canvas& canvas) {
  const auto name = lens_flare_optical_texture_names[index];
  if (name == "streak_fan") draw_streak_fan(canvas);
  else if (name == "light_leak_warm") draw_light_leak(canvas);
  else if (name == "light_leak_prism") draw_prism_leak(canvas);
  else if (name == "rainbow_halo") draw_rainbow(canvas, .6, .2, .08);
  else if (name == "iris_5") draw_iris(canvas, {.blades = 5, .rotation = -kPi * .5}, 51u);
  else if (name == "iris_6") draw_iris(canvas, {.blades = 6, .rotation = 0., .curve = .05}, 52u);
  else if (name == "iris_7_curved") draw_iris(canvas, {.blades = 7, .rotation = .2, .curve = .45, .fill = .3}, 53u);
  else if (name == "iris_8") draw_iris(canvas, {.blades = 8, .rotation = .1, .curve = .1, .fill = .34}, 54u);
  else if (name == "iris_9_curved") draw_iris(canvas, {.blades = 9, .rotation = 0., .curve = .6, .rim = .7}, 55u);
  else if (name == "bokeh_onion") draw_onion(canvas);
  else if (name == "bokeh_soap_bubble") draw_soap_bubble(canvas);
  else if (name == "bokeh_cats_eye") draw_cats_eye(canvas);
  else if (name == "bokeh_dusty") draw_dusty_bokeh(canvas);
  else if (name == "bokeh_mirror_ring") draw_mirror_ring(canvas);
  else if (name == "caustic_fan") draw_caustic_fan(canvas);
  else if (name == "chromatic_orb") draw_chromatic_orb(canvas);
  window(canvas);
}
} // namespace vecto::core::lens_flare_texture
