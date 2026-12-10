#include "brush_preset_art.hpp"
#include "brush_preset_geometry.hpp"

// Stamp artwork for scatter brushes and seamless tiles for pattern brushes.
namespace vecto::core::brush_art {
using namespace geometry;

std::vector<BrushArtShape> stipple_dot(std::uint64_t seed) {
  return {shape({blob({0, 0}, .07, .07, 0, .14, seed, 12)})};
}

std::vector<BrushArtShape> ink_splat(std::uint64_t seed) {
  Rng rng{seed};
  const auto edge_seed = rng.bits();
  std::vector<std::pair<double, double>> spikes;
  for (int i = 0; i < 7; ++i) spikes.push_back({rng.range(0, 2 * pi), rng.range(.06, .16)});
  Contour core;
  for (int i = 0; i < 72; ++i) {
    const double a = 2 * pi * i / 72;
    double r = .22 * (1 + .14 * noise(edge_seed, 3 + 1.5 * std::cos(a), 3) + .14 * noise(edge_seed + 7, 3 + 1.5 * std::sin(a), 3));
    for (const auto& [angle, reach] : spikes) {
      const double d = std::remainder(a - angle, 2 * pi);
      r += reach * std::exp(-d * d / .012);
    }
    core.push_back({std::cos(a) * r, std::sin(a) * r});
  }
  orient(core);
  std::vector<Contour> contours{std::move(core)};
  for (int i = 0; i < 11; ++i) {
    const double a = rng.range(0, 2 * pi), distance = rng.range(.3, .46), r = rng.range(.01, .045);
    const double stretch = rng.range(1, 2.2);
    contours.push_back(blob({std::cos(a) * distance, std::sin(a) * distance}, r * stretch, r, a, .15, rng.bits(), 12));
  }
  return {shape(std::move(contours))};
}

std::vector<BrushArtShape> spray_cluster(std::uint64_t seed) {
  // A dense centre of fine droplets thinning into sparse overspray.
  Rng rng{seed};
  std::vector<Contour> dots;
  for (int i = 0; i < 46; ++i) {
    const double a = rng.range(0, 2 * pi), d = .5 * std::pow(rng.unit(), 1.6), r = rng.range(.01, .03) * (1 - .5 * d);
    dots.push_back(blob({std::cos(a) * d, std::sin(a) * d}, r, r, 0, .2, rng.bits(), 6));
  }
  return {shape(std::move(dots))};
}

std::vector<BrushArtShape> bristle_clump(std::uint64_t seed) {
  // Short, roughly parallel bristle marks from one dab of a dry brush.
  Rng rng{seed};
  std::vector<Contour> marks;
  for (int i = 0; i < 12; ++i) {
    const double y = rng.range(-.42, .42), x = rng.range(-.2, .2), run = rng.range(.3, .8) * (1 - .4 * std::abs(y));
    const double tilt = rng.range(-.05, .05), half = rng.range(.012, .026);
    std::vector<Point> points;
    for (int k = 0; k <= 8; ++k) points.push_back({x + run * (k / 8. - .5), y + tilt * run * (k / 8. - .5)});
    marks.push_back(outline(points, [=](std::size_t k) { return half * std::sqrt(std::sin(pi * std::clamp(k / 8., .06, .94))); }, 6));
  }
  return {shape(std::move(marks))};
}

std::vector<BrushArtShape> leaf(std::uint64_t seed) {
  // A pointed leaf with a cut midrib and a short stem.
  Rng rng{seed};
  const double lean = rng.range(.8, 1.1), width = rng.range(.14, .24), tip = rng.range(.7, .9);
  Contour blade;
  for (int k = 0; k <= 40; ++k) {
    const double t = k / 40.;
    blade.push_back({t - .5, -width * std::pow(std::sin(pi * std::pow(t, tip)), .9)});
  }
  for (int k = 39; k > 0; --k) {
    const double t = k / 40.;
    blade.push_back({t - .5, width * lean * std::pow(std::sin(pi * std::pow(t, tip)), .9)});
  }
  orient(blade);
  Contour vein;
  for (int k = 0; k <= 16; ++k) vein.push_back({std::lerp(-.42, .35, k / 16.), -.012 * std::sin(pi * k / 16.)});
  for (int k = 15; k > 0; --k) vein.push_back({std::lerp(-.42, .35, k / 16.), .012 * std::sin(pi * k / 16.)});
  orient(vein);
  return {shape({std::move(blade), std::move(vein)}, 1, true),
          shape({outline({{-.5, 0}, {-.6, .025}, {-.66, .06}}, [](std::size_t) { return .014; }, 6)})};
}

std::vector<BrushArtShape> grass_tuft(std::uint64_t seed) {
  // Tapered blades growing from the path toward -y, leaning and curving apart.
  // Each blade is a closed outline with a flat base just below the path.
  Rng rng{seed};
  std::vector<Contour> blades;
  for (int i = 0; i < 6; ++i) {
    const double base = rng.range(-.3, .3), height = rng.range(.45, 1), lean = rng.range(-.25, .25) + base * .4;
    const double half = rng.range(.035, .06);
    Contour blade;
    const auto point = [&](double t, double side) {
      const double w = half * std::pow(1 - t, .9);
      return Point{base + lean * height * t * t + side * w, -height * t + .04 * (1 - t)};
    };
    for (int k = 0; k <= 16; ++k) blade.push_back(point(k / 16., -1));
    for (int k = 15; k >= 0; --k) blade.push_back(point(k / 16., 1));
    orient(blade);
    blades.push_back(std::move(blade));
  }
  return {shape(std::move(blades))};
}

std::vector<BrushArtShape> confetti_pieces() {
  // One paper piece per variant: strip, dot, triangle, square and curl.
  std::vector<Point> curl;
  for (int k = 0; k <= 20; ++k) curl.push_back({(k / 20. - .5) * .8, .12 * std::sin(k / 20. * 2 * pi)});
  Contour strip{{-.1, -.4}, {.1, -.4}, {.1, .4}, {-.1, .4}}, triangle{{0, -.3}, {.3, .22}, {-.3, .22}}, square{{-.22, -.22}, {.22, -.22}, {.22, .22}, {-.22, .22}};
  for (auto* contour : {&strip, &triangle, &square}) orient(*contour);
  std::vector<BrushArtShape> pieces{shape({strip}), shape({circle({0, 0}, .22, 28)}), shape({triangle}), shape({square}), shape(thick_polyline(curl, .07, 10))};
  for (std::uint32_t i = 0; i < pieces.size(); ++i) pieces[i].variant = i;
  return pieces;
}

std::vector<BrushArtShape> bokeh_disc(std::uint64_t seed) {
  // An out-of-focus highlight: the lens aperture's rounded polygon, a soft halo,
  // a brighter rim and faint mottling inside, all slightly irregular.
  Rng rng{seed};
  const int blades = 5 + int(rng.range(0, 4));
  const double roundness = rng.range(.35, .9), turn = rng.range(0, 2 * pi);
  const auto edge_seed = rng.bits();
  const auto aperture = [&](double radius, double roughness) {
    Contour result;
    for (int i = 0; i < 96; ++i) {
      const double a = 2 * pi * i / 96, sector = 2 * pi / blades;
      const double polygon = std::cos(pi / blades) / std::cos(std::remainder(a - turn, sector));
      const double r = radius * std::lerp(polygon, 1., roundness) *
          (1 + roughness * noise(edge_seed, 3 + 1.4 * std::cos(a), 2) + roughness * noise(edge_seed + 5, 3 + 1.4 * std::sin(a), 2));
      result.push_back({std::cos(a) * r, std::sin(a) * r});
    }
    orient(result);
    return result;
  };
  std::vector<BrushArtShape> result;
  for (const double halo : {.5, .47, .44}) result.push_back(shape({aperture(halo, .02)}, .13));
  result.push_back(shape({aperture(.41, .015)}, rng.range(.4, .6)));
  result.push_back(shape({aperture(.41, .015), aperture(.36, .02)}, rng.range(.35, .55), true));
  std::vector<Contour> mottling;
  for (int i = 0; i < 4; ++i) {
    const double a = rng.range(0, 2 * pi), d = rng.range(0, .2), r = rng.range(.06, .14);
    mottling.push_back(blob({std::cos(a) * d, std::sin(a) * d}, r, r * rng.range(.7, 1), a, .2, rng.bits(), 16));
  }
  result.push_back(shape(std::move(mottling), .15));
  return result;
}

std::vector<BrushArtShape> sparkle() {
  // Variants: a four-point sparkle with a glint, a slim tall sparkle, a small dot.
  const auto star = [](double sharpness, double tall) {
    Contour contour;
    for (int k = 0; k < 96; ++k) {
      const double a = 2 * pi * k / 96;
      const double r = .5 / std::pow(std::pow(std::abs(std::cos(a)), sharpness) + std::pow(std::abs(std::sin(a)), sharpness), 1 / sharpness);
      contour.push_back({std::cos(a) * r * (1 - .35 * (1 - tall)), std::sin(a) * r * tall});
    }
    orient(contour);
    return contour;
  };
  std::vector<BrushArtShape> result{shape({star(.55, 1), circle({.34, -.3}, .05, 16)}), shape({star(.42, 1)}), shape({circle({0, 0}, .12, 20)})};
  for (std::uint32_t i = 0; i < result.size(); ++i) result[i].variant = i;
  return result;
}

std::vector<BrushArtShape> rounded_dash() {
  return {shape({outline({{-.8, 0}, {.8, 0}}, [](std::size_t) { return .5; }, 16)})};
}

std::vector<BrushArtShape> dot() { return {shape({circle({0, 0}, .5, 32)})}; }

std::vector<BrushArtShape> stitch() {
  // A slightly slanted running stitch.
  const double c = std::cos(.08), s = std::sin(.08);
  return {shape({outline({{-1.8 * c, -1.8 * s}, {1.8 * c, 1.8 * s}}, [](std::size_t) { return .5; }, 14)})};
}

std::vector<BrushArtShape> squiggle() {
  constexpr double amplitude = .32, half = .12;
  Contour top, bottom;
  for (int i = 0; i <= 64; ++i) {
    const double x = -1 + 2. * i / 64, y = amplitude * std::sin(pi * x);
    const double slope = amplitude * pi * std::cos(pi * x), length = std::hypot(1., slope);
    top.push_back({x - slope / length * half, y + half / length});
    bottom.push_back({x + slope / length * half, y - half / length});
  }
  std::ranges::reverse(bottom);
  top.insert(top.end(), bottom.begin(), bottom.end());
  orient(top);
  return {shape({std::move(top)})};
}

std::vector<BrushArtShape> zigzag() {
  // One period with sharp mitred peaks; ends continue the rising segment so
  // consecutive tiles meet on the same line.
  return {shape({mitred_band({{-1, 0}, {-.5, .32}, {.5, -.32}, {1, 0}}, .1)})};
}

std::vector<BrushArtShape> loop_doodle() {
  // A prolate trochoid: one loop per tile, joined where the line runs level.
  constexpr double period = 1.1, radius = .43;
  std::vector<Point> points;
  for (int k = 0; k <= 96; ++k) {
    const double t = -pi + 2 * pi * k / 96;
    points.push_back({period * t / (2 * pi) - radius * std::sin(t), radius * std::cos(t) + .02});
  }
  return {shape(thick_polyline(points, .065, 10))};
}

std::vector<BrushArtShape> marching_dots() {
  // Big and small dots; the preset spacing makes all centres evenly spaced.
  return {shape({circle({-.6, 0}, .5, 36), circle({.6, 0}, .25, 24)})};
}

std::vector<BrushArtShape> ribbon_twist() {
  // Two lobes of a flat ribbon pinched where it turns over; the back face is a tint.
  const auto lobe = [](double from) {
    Contour contour;
    for (int k = 0; k <= 40; ++k) {
      const double x = from + 2. * k / 40;
      contour.push_back({x, .45 * std::sin(pi * (x - from) / 2) + .06 * std::sin(pi * (x - from))});
    }
    for (int k = 39; k > 0; --k) {
      const double x = from + 2. * k / 40;
      contour.push_back({x, -.45 * std::sin(pi * (x - from) / 2) + .06 * std::sin(pi * (x - from))});
    }
    orient(contour);
    return contour;
  };
  return {tint({lobe(-2)}, 0), tint({lobe(0)}, .45)};
}
}  // namespace vecto::core::brush_art
