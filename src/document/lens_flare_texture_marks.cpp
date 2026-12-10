#include "lens_flare_texture_marks.hpp"

#include <cmath>

namespace vecto::core::lens_flare_texture {
void speck(Canvas& canvas, double u, double v, double radius, double strength, double rim) {
  const double minimum = canvas.px() * .75;
  const double drawn = std::max(radius, minimum);
  const double energy = strength * std::min(1., (radius * radius) / (drawn * drawn) * 1.6);
  canvas.splat(u, v, drawn * 1.6, [&](double du, double dv, double* out) {
    const double d = std::hypot(du, dv) / drawn;
    double value = smooth(1.15, .75, d) * (rim > 0 ? (1. - rim) * .55 : 1.);
    if (rim > 0) value += rim * std::exp(-(d - .92) * (d - .92) / .02);
    screen(out, energy * value);
  });
}

void dust_grain(Canvas& canvas, double u, double v, double radius, double strength, Random& random) {
  const double minimum = canvas.px() * .75;
  const double drawn = std::max(radius, minimum);
  const double energy = strength * std::min(1., (radius * radius) / (drawn * drawn) * 1.6);
  const double turn = random.range(0., 2. * kPi);
  const double cosine = std::cos(turn);
  const double sine = std::sin(turn);
  const double squash = random.range(1., 1.7);
  const double wave2 = random.range(-.3, .3);
  const double wave3 = random.range(-.25, .25);
  canvas.splat(u, v, drawn * 1.8, [&](double du, double dv, double* out) {
    const double x = cosine * du + sine * dv;
    const double y = squash * (cosine * dv - sine * du);
    const double reach = std::hypot(x, y);
    const double nx = x / std::max(reach, 1e-9);
    const double ny = y / std::max(reach, 1e-9);
    const double bent = 1. + wave2 * (nx * nx - ny * ny) + wave3 * ny * (3. - 4. * ny * ny);
    screen(out, energy * smooth(1.15, .55, reach / (drawn * bent)));
  });
}

void dust_blur(Canvas& canvas, double u, double v, double radius, double strength) {
  canvas.splat(u, v, radius * 2., [&](double du, double dv, double* out) {
    screen(out, strength * std::exp(-(du * du + dv * dv) / (radius * radius)));
  });
}

void dust_fibres(Canvas& canvas, Random& random, int count) {
  for (int i = 0; i < count; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double angle = random.range(0., 2. * kPi);
    const double length = log_range(random, .012, .05);
    const double bend = random.range(-.3, .3) * length;
    const double x = std::cos(angle);
    const double y = std::sin(angle);
    const std::array<double, 6> curve{u, v, u + x * length * .5 - y * bend, v + y * length * .5 + x * bend,
                                      u + x * length, v + y * length};
    hairline(canvas, curve, .0007, random.range(.3, .7), std::uint32_t(900 + i));
  }
}

void hairline(Canvas& canvas, const std::array<double, 6>& curve, double width, double strength, std::uint32_t seed) {
  const double px = canvas.px();
  const double drawn = std::max(width, px * .6);
  const double energy = strength * std::min(1., width / drawn * 1.3);
  const double length = std::hypot(curve[4] - curve[0], curve[5] - curve[1]) + 1e-6;
  const int steps = std::max(2, int(length / (px * .5)));
  for (int i = 0; i <= steps; ++i) {
    const double t = double(i) / steps;
    const double a = (1. - t) * (1. - t);
    const double b = 2. * (1. - t) * t;
    const double c = t * t;
    const double u = a * curve[0] + b * curve[2] + c * curve[4];
    const double v = a * curve[1] + b * curve[3] + c * curve[5];
    const double broken = smooth(.32, .5, noise(t * length * 60., 0., seed));
    const double ends = smooth(0., .08, t) * smooth(1., .92, t);
    const double value = energy * broken * ends;
    if (value <= 0) continue;
    canvas.splat(u, v, drawn * 2.5, [&](double du, double dv, double* out) {
      lighten(out, value * std::exp(-(du * du + dv * dv) / (drawn * drawn)));
    });
  }
}

void stroke(Canvas& canvas, const Stroke& line) {
  const double px = canvas.px();
  const double length = std::hypot(line.to_u - line.from_u, line.to_v - line.from_v);
  // Wide soft lines overlap with far fewer splats than thin ones need.
  const double spacing = std::max(px * .5, std::min(line.width_from, line.width_to) * .35);
  const int steps = std::max(1, int(length / spacing));
  for (int i = 0; i <= steps; ++i) {
    const double t = double(i) / steps;
    const double width = mix(line.width_from, line.width_to, t);
    const double drawn = std::max(width, px * .6);
    const double energy = mix(line.strength_from, line.strength_to, t) * std::min(1., width / drawn * 1.3);
    canvas.splat(mix(line.from_u, line.to_u, t), mix(line.from_v, line.to_v, t), drawn * 2.5,
                 [&](double du, double dv, double* out) {
                   lighten(out, energy * std::exp(-(du * du + dv * dv) / (drawn * drawn)));
                 });
  }
}
} // namespace vecto::core::lens_flare_texture
