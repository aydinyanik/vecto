#include "lens_flare_texture_marks.hpp"

#include <cmath>

// A frozen front element: crystals grow from the rim and from specks on the glass, always
// branching near 60 degrees as ice does, over a crust of fine rime and milky haze.
namespace vecto::core::lens_flare_texture {
namespace {
// How close a point is to the rim of the frame: 0 in the centre, 1 at the middle of an
// edge, more in a corner. Rounded, so a frost line never traces the square of the frame.
double rim_closeness(double u, double v) noexcept {
  const double squared = u * u + v * v;
  return std::sqrt(std::sqrt(u * u * u * u + v * v * v * v) * .55 + squared * .45);
}

struct Arm final {
  double u, v, heading, length, width, strength;
  int depth;
};

// One crystal arm: nearly straight, thinning towards its tip, throwing barbs to both
// sides that repeat the same growth at a smaller scale, which makes the fern shape.
void grow_arm(Canvas& canvas, Random& random, Arm arm) {
  const int pieces = std::max(3, int(arm.length / .012));
  const double step = arm.length / pieces;
  double side = random.next() < .5 ? -1. : 1.;
  for (int k = 0; k < pieces; ++k) {
    const double t = double(k) / pieces;
    const double next_t = double(k + 1) / pieces;
    const double wander = random.range(-.07, .07);
    arm.heading += wander;
    const double end_u = arm.u + std::cos(arm.heading) * step;
    const double end_v = arm.v + std::sin(arm.heading) * step;
    stroke(canvas, {arm.u, arm.v, end_u, end_v, arm.width * (1. - .8 * t), arm.width * (1. - .8 * next_t),
                    arm.strength * (1. - .55 * t), arm.strength * (1. - .55 * next_t)});
    const double chance = random.next();
    if (arm.depth > 0 && chance < .62) {
      const double spread = random.range(.92, 1.18);
      const double share = random.range(.22, .5);
      const double barb_length = arm.length * share * (1.05 - t);
      if (barb_length > .007) {
        grow_arm(canvas, random, {arm.u, arm.v, arm.heading + side * spread, barb_length, arm.width * .62,
                                  arm.strength * .82, arm.depth - 1});
      }
      side = -side;
    }
    arm.u = end_u;
    arm.v = end_v;
  }
}

// Ferns reaching in from the rim, then six-armed stars grown from specks on the glass.
void grow_frost(Canvas& canvas, Random& random, int ferns, int stars, double strength) {
  for (int i = 0; i < ferns; ++i) {
    const double around = random.range(0., 2. * kPi);
    const double reach = 1.35;
    const double u = std::clamp(std::cos(around) * reach, -1.03, 1.03);
    const double v = std::clamp(std::sin(around) * reach, -1.03, 1.03);
    const double inward = std::atan2(-v, -u) + random.range(-.75, .75);
    const double length = log_range(random, .3, .95);
    const double width = random.range(.0022, .0042);
    const double gain = random.range(.6, 1.);
    grow_arm(canvas, random, {u, v, inward, length, width, strength * gain, 3});
  }
  for (int i = 0; i < stars; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double start = random.range(0., kPi / 3.);
    const double length = log_range(random, .06, .24);
    const double gain = random.range(.4, .85);
    for (int arm = 0; arm < 6; ++arm) {
      const double uneven = random.range(.65, 1.15);
      grow_arm(canvas, random, {u, v, start + arm * kPi / 3., length * uneven, .0018, strength * gain, 2});
    }
  }
}
} // namespace

void frost_ferns(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  Random random(s + 1101u);
  grow_frost(canvas, random, 46, 16, .95);
  canvas.each([s](double u, double v, double* out) {
    // Milky haze thickening towards the rim, broken by a fine grain of rime.
    const double edge = rim_closeness(u, v) + .4 * (fbm(u * 1.7, v * 1.7, s + 41u, 4) - .5);
    const double haze = smooth(.45, 1.15, edge);
    const double grain = fbm(u * 60., v * 60., s + 42u, 2);
    screen(out, haze * (.1 + .24 * grain) + .025 * fbm(u * 4., v * 4., s + 43u, 3));
  });
}

void hoarfrost(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  // A crust creeping in unevenly: thick drifts, long gaps, an open middle.
  const auto crust = [s](double u, double v) {
    const double edge = rim_closeness(u, v) + 1.05 * (fbm(u * 1.5 + 3., v * 1.5, s + 44u, 5) - .5);
    return smooth(.62, 1.02, edge);
  };
  canvas.each([&](double u, double v, double* out) {
    // Packed crystals: bright cell centres in clusters, finer ones between them.
    const double density = crust(u, v);
    const double clusters = fbm(u * 7., v * 7., s + 47u, 3);
    const double coarse = smooth(.42, .05, cells(u * 70., v * 70., s + 45u).nearest) * smooth(.36, .62, clusters);
    const double fine = smooth(.5, .1, cells(u * 190., v * 190., s + 46u).nearest);
    out[0] = density * (.08 + .18 * clusters + .46 * coarse + .16 * fine);
  });
  // Needles standing out of the crust, leaning towards the middle of the lens.
  Random random(s + 1202u);
  for (int i = 0; i < 15000; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double accept = random.next();
    const double lean = random.range(-1.1, 1.1);
    const double length = log_range(random, .006, .045);
    const double strength = random.range(.3, .95);
    if (accept > crust(u, v) * .9) continue;
    const double heading = std::atan2(-v, -u) + lean;
    stroke(canvas, {u, v, u + std::cos(heading) * length, v + std::sin(heading) * length, .0013, .0005, strength,
                    strength * .3});
  }
}

namespace {
// One fracture: long nearly straight runs with sudden small kinks, each run a thin bright
// line in a faint white plane, splitting now and then into a smaller crack.
void grow_crack(Canvas& canvas, Random& random, double u, double v, double heading, double length, double strength,
                int depth) {
  double left = length;
  while (left > .01) {
    const double run = std::min(left, log_range(random, .025, .15));
    const double kink = random.range(-.3, .3);
    const double fade = random.range(.45, 1.);
    heading += kink;
    const double end_u = u + std::cos(heading) * run;
    const double end_v = v + std::sin(heading) * run;
    const double through = 1. - .55 * (1. - left / length);
    const double value = strength * fade * through;
    stroke(canvas, {u, v, end_u, end_v, .008, .008, value * .18, value * .18});
    stroke(canvas, {u, v, end_u, end_v, .0024, .0016, value, value * .85});
    const double chance = random.next();
    if (depth > 0 && chance < .42) {
      const double side = random.next() < .5 ? -1. : 1.;
      const double spread = random.range(.45, 1.05);
      const double share = random.range(.25, .6);
      grow_crack(canvas, random, end_u, end_v, heading + side * spread, left * share, strength * .75, depth - 1);
    }
    u = end_u;
    v = end_v;
    left -= run;
  }
}
} // namespace

void cracked_ice(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  const double line_width = std::max(.0018, canvas.px() * .7);
  Random random(s + 1303u);
  // Fractures run out from a few points of stress, some of them outside the frame.
  for (int centre = 0; centre < 4; ++centre) {
    const double u = random.range(-1.15, 1.15);
    const double v = random.range(-1.15, 1.15);
    const int arms = int(random.range(5., 10.));
    const double start = random.range(0., 2. * kPi);
    for (int arm = 0; arm < arms; ++arm) {
      const double uneven = random.range(-.28, .28);
      const double length = log_range(random, .5, 1.9);
      const double strength = random.range(.5, .95);
      grow_crack(canvas, random, u, v, start + (arm + uneven) * 2. * kPi / arms, length, strength, 3);
    }
  }
  canvas.each([&](double u, double v, double* out) {
    const double warp_u = u + .2 * (fbm(u * 3.1 + 5., v * 3.1, s + 48u, 3) - .5);
    const double warp_v = v + .2 * (fbm(u * 3.1, v * 3.1 - 4., s + 49u, 3) - .5);
    // Fine crazing, gathered in a few patches.
    const auto fine = cells(warp_u * 12., warp_v * 12., s + 53u);
    const double fine_gap = (fine.second - fine.nearest) / 12.;
    const double patches = smooth(.56, .72, fbm(u * 1.8 - 3., v * 1.8 + 6., s + 54u, 3));
    const double crazing = std::exp(-std::pow(fine_gap / line_width, 2.)) * patches;
    // Milky ice with drifts of white.
    const double milk = smooth(.34, .72, fbm(u * 1.5, v * 1.5 + 2., s + 55u, 5));
    const double grain = fbm(u * 45., v * 45., s + 56u, 2);
    const double body = .04 + milk * (.12 + .1 * grain);
    out[0] = clamp01(1. - (1. - out[0]) * (1. - body) * (1. - .2 * crazing));
  });
  // Air trapped in the ice: bubbles, and thin streams of them.
  for (int i = 0; i < 420; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double accept = random.next();
    const double radius = log_range(random, .0012, .0075);
    const double strength = random.range(.3, .75);
    if (accept > smooth(.34, .6, fbm(u * 2.6 + 2., v * 2.6, s + 57u, 3))) continue;
    speck(canvas, u, v, radius, strength, .65);
  }
  for (int i = 0; i < 90; ++i) {
    const double u = random.signed_unit();
    const double v = random.signed_unit();
    const double heading = random.range(-1.9, -1.2);
    const double length = log_range(random, .02, .11);
    const double strength = random.range(.2, .5);
    stroke(canvas, {u, v, u + std::cos(heading) * length, v + std::sin(heading) * length, .0011, .0006, strength,
                    strength * .4});
  }
}

void frozen_over(Canvas& canvas) {
  const std::uint32_t s = canvas.variant();
  Random random(s + 1404u);
  grow_frost(canvas, random, 54, 22, .9);
  Nudge nudge(canvas);
  const double hole_u = nudge(.14, .4);
  const double hole_v = nudge(.1, .4);
  canvas.each([=](double u, double v, double* out) {
    // Rime over the whole glass: uneven white drifts and small crystal facets.
    const double drifts = fbm(u * 1.8, v * 1.8 + 3., s + 58u, 5);
    const double fine = fbm(u * 70., v * 70., s + 59u, 2);
    const auto crystal = cells(u * 30., v * 30., s + 60u);
    const double facets = smooth(.09, 0., crystal.second - crystal.nearest) * smooth(.4, .65, fbm(u * 5., v * 5., s + 61u, 3));
    const double base = .1 + .26 * smooth(.3, .72, drifts) + .17 * fine * drifts + .14 * facets;
    // A clear patch melted free off the middle of the lens: a torn soft edge, thinning
    // ice inside it, and frost crystals surviving longest.
    const double hole = std::hypot((u + hole_u) / .62, (v - hole_v) / .44) + .95 * (fbm(u * 2.3 + 8., v * 2.3, s + 62u, 5) - .5);
    const double frozen = smooth(.62, 1.12, hole);
    const double covered = 1. - (1. - out[0] * (.3 + .7 * frozen)) * (1. - base * frozen * frozen);
    out[0] = clamp01(covered + .012 * (1. - frozen));
  });
}
} // namespace vecto::core::lens_flare_texture
