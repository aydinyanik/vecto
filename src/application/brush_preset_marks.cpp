#include "brush_preset_art.hpp"
#include "brush_preset_geometry.hpp"

// Directional artwork for art brushes with Guides fitting: the start and end
// designs keep their natural size while only the plain middle stretches.
namespace vecto::core::brush_art {
using namespace geometry;
namespace {
Contour rectangle(double left, double top, double right, double bottom) {
  Contour result{{left, top}, {right, top}, {right, bottom}, {left, bottom}};
  orient(result);
  return result;
}
Contour straight(double from, double to, double half) {
  return outline({{from, 0}, {to, 0}}, [=](std::size_t) { return half; }, 14);
}
// A ring as an even-odd pair of circles.
std::vector<Contour> ring(Point centre, double outer, double inner) {
  return {circle(centre, outer, 48), circle(centre, inner, 40)};
}
}  // namespace

std::vector<BrushArtShape> annotation_arrow(std::uint64_t seed) {
  // A marker arrow drawn by hand: slightly wobbly shaft and two separately drawn,
  // not-quite-symmetric barbs with round marker ends.
  constexpr double tip = 2.94, half = .065;
  const auto wobble = Rng{seed}.bits();
  std::vector<Point> shaft;
  for (double x = -2.92; x < tip; x += .1) shaft.push_back({x, .03 * noise(wobble, x * .7) * smoothstep(tip, tip - 1, x)});
  shaft.push_back({tip, 0});
  const auto shaft_half = [&](std::size_t i) { return half * (.8 + .2 * smoothstep(-2.9, -2.3, shaft[i].x)); };
  const auto barb = [&](Point end, double bow) {
    std::vector<Point> points;
    for (int k = 0; k <= 8; ++k) {
      const double t = k / 8.;
      points.push_back({std::lerp(tip, end.x, t) + bow * std::sin(pi * t) * end.y, std::lerp(0., end.y, t) - bow * std::sin(pi * t) * .4});
    }
    return outline(points, [](std::size_t) { return half; });
  };
  return {shape({outline(shaft, shaft_half), barb({tip - .72, .41}, .05), barb({tip - .66, -.37}, -.04)})};
}

std::vector<BrushArtShape> flow_connector() {
  constexpr double x0 = -3, x1 = 3, dot = .2, line = .065;
  Contour shaft{{x0 + dot, -line}, {x1 - .6, -line}, {x1 - .6, line}, {x0 + dot, line}};
  orient(shaft);
  const Contour head = rounded({{x1, 0}, {x1 - .65, .28}, {x1 - .65, -.28}}, .05);
  return {shape({circle({x0 + dot, 0}, dot), std::move(shaft), head})};
}

std::vector<BrushArtShape> motion_trail() {
  // Translucent layers share one trail envelope and fade in over a long, soft
  // ramp, so their accumulation reads as a smooth gradient behind a solid head.
  constexpr double x0 = -3.5, centre = 3, radius = .5;
  const auto envelope = [=](double x) { return radius * std::pow(std::clamp((x - x0) / (centre - x0), 0., 1.), .45); };
  std::vector<BrushArtShape> shapes;
  constexpr int layers = 22;
  for (int k = 0; k < layers; ++k) {
    const double start = x0 + (centre - x0) * k / layers;
    const double ramp = .55 * (centre - start);
    const auto half = [=](double x) { return envelope(x) * std::sqrt(smoothstep(start, start + ramp, x)); };
    shapes.push_back(shape({band(start, centre, .04, half, [=](double x) { return -half(x); })}, .11));
  }
  shapes.push_back(shape({circle({centre, 0}, radius, 48)}));
  return shapes;
}

std::vector<BrushArtShape> callout_leader() {
  // A target marker on the subject, a hairline leader and a bar where the label sits.
  constexpr double x0 = -3, x1 = 3;
  auto target = ring({x0 + .3, 0}, .3, .2);
  // The leader starts flat inside the ring band so it never enters the ring's gap.
  std::vector<Contour> solid{circle({x0 + .3, 0}, .1), rectangle(x0 + .55, -.04, x1 - .06, .04), rounded(rectangle(x1 - .09, -.32, x1, .32), .03)};
  return {shape(std::move(target), 1, true), shape(std::move(solid))};
}

std::vector<BrushArtShape> spec_redline() {
  // A dimension line: end ticks with arrowheads pointing out to them.
  constexpr double x0 = -3, x1 = 3, gap = .05;  // arrow tips touch the ticks
  std::vector<Contour> contours{rectangle(x0, -.5, x0 + .05, .5), rectangle(x1 - .05, -.5, x1, .5),
      rectangle(x0 + gap + .3, -.028, x1 - gap - .3, .028)};
  for (const double side : {-1., 1.}) {
    const double tip = side < 0 ? x0 + gap : x1 - gap, base = tip - side * .38;
    contours.push_back(rounded({{tip, 0}, {base, -.16}, {base, .16}}, .012));
  }
  return {shape(std::move(contours))};
}

std::vector<BrushArtShape> route_line() {
  // A cased map route from a start ring to a location pin standing on the end.
  constexpr double x0 = -3.5, x1 = 3.5, pin = x1 - .3;
  auto pin_body = circle({pin, -.95}, .42, 48);
  Contour pin_point{{pin, -.02}, {pin + .33, -.72}, {pin - .33, -.72}};
  orient(pin_point);
  return {tint({straight(x0 + .3, pin, .2)}, 0), tint({straight(x0 + .3, pin, .12)}, .55),
          tint({circle({x0 + .3, 0}, .3, 48)}, 0), tint({circle({x0 + .3, 0}, .17, 40)}, .96),
          tint({std::move(pin_body), std::move(pin_point)}, 0), tint({circle({pin, -.95}, .17, 40)}, .96)};
}

std::vector<BrushArtShape> timeline() {
  constexpr double x0 = -3, x1 = 3;
  auto start = ring({x0 + .32, 0}, .32, .19);
  std::vector<Contour> solid{circle({x0 + .32, 0}, .1), rectangle(x0 + .575, -.09, x1 - .4, .09),
      rounded({{x1, 0}, {x1 - .48, .3}, {x1 - .48, -.3}}, .06)};
  return {shape(std::move(start), 1, true), shape(std::move(solid))};
}

std::vector<BrushArtShape> emphasis_underline(std::uint64_t seed) {
  // A quick marker swoosh under a headline plus a shorter, lighter return stroke.
  constexpr double x0 = -3, x1 = 3;
  const auto wobble = Rng{seed}.bits();
  const auto stroke = [&](double from, double to, double width, double rise, double offset, std::uint64_t s) {
    std::vector<Point> points;
    for (int k = 0; k <= 60; ++k) {
      const double t = k / 60., x = std::lerp(from, to, t);
      points.push_back({x, offset - rise * std::sin(pi * t) + .015 * noise(s, x * 1.3)});
    }
    return outline(points, [=](std::size_t k) {
      const double t = k / 60.;
      return width * std::pow(std::sin(pi * std::clamp(t, .02, .98)), .55) * (1 - .35 * t);
    });
  };
  return {shape({stroke(x0, x1, .16, .1, -.08, wobble), stroke(x0 + 1, x1 - .6, .07, .05, .24, wobble + 3)})};
}

std::vector<BrushArtShape> washi_tape(std::uint64_t seed) {
  // A translucent paper strip with torn, zig-zag ends and faint fibres.
  constexpr double x0 = -4, x1 = 4, half = .42;
  Rng rng{seed};
  const auto torn = [&](double x, double direction) {
    Contour edge;
    for (int k = 0; k <= 14; ++k) {
      const double y = std::lerp(-half, half, k / 14.) + (k % 14 ? rng.range(-.012, .012) : 0);
      edge.push_back({x + direction * ((k % 2) * .11 + rng.range(0, .05)), y});
    }
    return edge;
  };
  const auto start = torn(x0, 1), end = torn(x1, -1);
  Contour strip;
  for (double x = start.back().x; x < end.back().x; x += .1) strip.push_back({x, half + .004 * noise(seed, x * 7)});
  for (auto it = end.rbegin(); it != end.rend(); ++it) strip.push_back(*it);
  for (double x = end.front().x; x > start.front().x; x -= .1) strip.push_back({x, -half + .004 * noise(seed + 1, x * 7)});
  strip.insert(strip.end(), start.begin(), start.end());
  orient(strip);
  std::vector<Contour> fibres;
  for (int i = 0; i < 26; ++i) {
    const double x = rng.range(x0 + .3, x1 - 1.3), y = rng.range(-half + .05, half - .05), run = rng.range(.3, 1.2);
    fibres.push_back(outline({{x, y}, {x + run, y + rng.range(-.02, .02)}}, [&](std::size_t) { return .006; }, 6));
  }
  return {shape({std::move(strip)}, .6), shape(std::move(fibres), .18)};
}

std::vector<BrushArtShape> neon_tube() {
  // A soft halo of translucent bands around a saturated tube with a pale core.
  constexpr double x0 = -3, x1 = 3, inset = .5;
  std::vector<BrushArtShape> shapes;
  for (const double half : {.5, .43, .36, .29}) shapes.push_back(tint({straight(x0 + inset, x1 - inset, half)}, 0, .09));
  shapes.push_back(tint({straight(x0 + inset, x1 - inset, .16)}, 0));
  shapes.push_back(tint({straight(x0 + inset, x1 - inset, .06)}, .78));
  return shapes;
}

std::vector<BrushArtShape> circuit_trace() {
  constexpr double x0 = -3, x1 = 3, pad = .3;
  auto pads = ring({x0 + pad, 0}, pad, .14);
  for (auto& contour : ring({x1 - pad, 0}, pad, .14)) pads.push_back(std::move(contour));
  return {shape(std::move(pads), 1, true), shape({rectangle(x0 + 2 * pad - .02, -.07, x1 - 2 * pad + .02, .07)})};
}

std::vector<BrushArtShape> burst_accent() {
  // A line gaining weight toward a small fan of emphasis ticks.
  constexpr double x0 = -3, x1 = 3, focus = x1 - .75;
  std::vector<Point> line;
  for (int k = 0; k <= 20; ++k) line.push_back({std::lerp(x0 + .03, focus - .1, k / 20.), 0});
  std::vector<Contour> contours{outline(line, [](std::size_t k) { return std::lerp(.02, .07, k / 20.); })};
  for (const double degrees : {-60., -30., 0., 30., 60.}) {
    const double a = degrees * pi / 180, reach = degrees == 0 ? .45 : .36;
    const Point from{focus + std::cos(a) * .22, std::sin(a) * .22}, to{focus + std::cos(a) * (.22 + reach), std::sin(a) * (.22 + reach)};
    contours.push_back(outline({from, {std::lerp(from.x, to.x, .5), std::lerp(from.y, to.y, .5)}, to},
                               [](std::size_t k) { return k == 2 ? .03 : .06; }));
  }
  return {shape(std::move(contours))};
}
}  // namespace vecto::core::brush_art
