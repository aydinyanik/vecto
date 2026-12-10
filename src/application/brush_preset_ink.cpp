#include "brush_preset_art.hpp"
#include "brush_preset_geometry.hpp"
#include <ranges>

// Hand-inked artwork in the spirit of cartoon inking and engraving brushes: heavy
// heads that drag out into thinner tails, softly worn edges, ink skips and stray
// flecks. Nothing here is symmetric along or across the stroke, and nothing ends
// in a sharp point or corner: every end closes with a round cap.
namespace vecto::core::brush_art {
using namespace geometry;
namespace {
using Profile = std::function<double(double)>;
// Width factor for one worn edge: a slow wobble, gentle grain and sparse, wide
// scallops where the ink skipped. All terms are smooth, so the edge bumps but
// never creases. Each edge wears with its own seed.
double worn(std::uint64_t seed, double x, double rough) {
  const double wobble = .22 * noise(seed, x * 1.6, 2);
  const double grain = .1 * noise(seed + 11, x * 7, 2);
  const double dip = std::max(0., noise(seed + 23, x * 2.6));
  const double e = 1 + rough * (wobble + grain - .65 * dip * dip * dip);
  // Thin spots ease toward a floor instead of meeting it at a corner.
  return e > .55 ? e : .35 + .2 * std::exp((e - .55) / .2);
}
// A stroke from a to b around centre with worn edges. The half width never drops
// below tip, and each end closes with a round cap sized to the local width;
// a shorter cap length gives a flatter, still fully rounded elliptical end.
Contour worn_band(std::uint64_t seed, double a, double b, double rough, const Profile& centre, const Profile& half,
                  double tip, double cap = 1e9) {
  const auto capped = [=](double x) {
    const double w = std::max(half(x), tip), r = std::min(w, cap), d = std::min(x - a, b - x);
    if (d >= r) return w;
    const double t = std::max(0., d) / r;
    return w * std::sqrt(t * (2 - t));
  };
  // Paper tooth: a fine grain of tiny bumps on every edge, about a pixel deep at
  // ordinary brush sizes, fading out on hairlines so they do not break apart.
  const auto tooth = [](std::uint64_t s, double x, double h) { return .014 * std::min(1., h / .04) * plain_noise(s, x * 34, 2); };
  // Sample densely where the line is wide enough to show the tooth and coarsely
  // along hairlines, keeping whole brushes inside the artwork point budget.
  std::vector<double> xs;
  for (double x = a; x < b; x += capped(x) > .025 ? .009 : .03) xs.push_back(x);
  xs.push_back(b);
  // Extra samples crowd into each cap so it closes as an arc.
  for (const auto& [end, dir] : {std::pair{a, 1.}, std::pair{b, -1.}}) {
    const double r = std::min({.5 * (b - a), 1.2 * std::max(half(end + dir * tip), tip), 1.2 * std::max(cap, tip)});
    for (int k = 1; k < 16; ++k) xs.push_back(end + dir * r * (1 - std::cos(k / 16. * pi / 2)));
  }
  std::ranges::sort(xs);
  const auto top = seed, bottom = seed * 31 + 7;
  Contour result;
  for (const double x : xs) {
    const double h = capped(x);
    result.push_back({x, centre(x) + h * worn(top, x, rough) + tooth(top + 71, x, h)});
  }
  for (const double x : xs | std::views::reverse) {
    const double h = capped(x);
    result.push_back({x, centre(x) - h * worn(bottom, x, rough) - tooth(bottom + 71, x, h)});
  }
  orient(result);
  return result;
}
// Stray ink flecks around a point: soft, slightly lumpy drops.
void flecks(std::vector<Contour>& out, Rng& rng, int count, Point at, double reach_x, double reach_y, double size) {
  for (int i = 0; i < count; ++i) {
    const double r = size * rng.range(.4, 1);
    const Point p{at.x + reach_x * rng.range(-1, 1), at.y + reach_y * rng.range(-1, 1)};
    out.push_back(blob(p, r * rng.range(1, 1.8), r, rng.range(-.3, .3), .2, rng.bits(), 20));
  }
}
struct Scratches final {
  int lines;
  double spread, thin, thick, reach, breaks, rough;
  int chips;
};
// Parallel strokes that land heavily near the start and run dry at uneven
// lengths, breaking where the tool skipped and shedding chips past their tails.
std::vector<BrushArtShape> scratches(std::uint64_t seed, const Scratches& p) {
  constexpr double length = 10, x0 = -length / 2, x1 = length / 2;
  Rng rng{seed};
  std::vector<Contour> ink;
  for (int i = 0; i < p.lines; ++i) {
    // Lines bunch unevenly across the stroke instead of sitting on a grid.
    const double y = p.spread * ((i + rng.range(.1, .9)) / p.lines * 2 - 1);
    const double head = x0 + rng.range(0, .4) + .8 * std::pow(rng.unit(), 2);
    const double tail = std::lerp(head + 1.2, x1 - .1, std::pow(rng.unit(), 1 / (.5 + p.reach)));
    const double weight = rng.range(p.thin, p.thick), dry = rng.range(.5, 1.6), drift = rng.range(-.005, .005);
    const double tip = .5 * weight * .3;
    const auto s = rng.bits();
    const Profile centre = [=](double x) { return y + drift * (x - head) + .012 * noise(s + 1, x * .8); };
    const Profile half = [=](double x) {
      const double t = std::clamp((x - head) / (tail - head), 0., 1.);
      return .5 * weight * std::pow(1 - t, dry) * (1 + .25 * noise(s + 2, x * 1.1));
    };
    double a = head;
    for (int piece = 0; a < tail - .1; ++piece) {
      double b = rng.unit() < p.breaks ? std::min(tail, a + rng.range(.6, 3.5)) : tail;
      if (tail - b < .25) b = tail;
      ink.push_back(worn_band(s + 97 * piece, a, b, p.rough, centre, half, tip));
      // Gaps start small and widen as the line runs dry.
      a = b + rng.range(.08, .25) * (1 + 3 * (b - head) / (tail - head));
    }
    for (int k = 0, chips = int(rng.range(0, p.chips + 1)); k < chips; ++k) {
      const double from = tail + rng.range(.1, 1.2), to = from + rng.range(.12, .5);
      if (to > x1 - .05) break;
      const double w = .5 * weight * rng.range(.25, .5);
      ink.push_back(worn_band(rng.bits(), from, to, p.rough, centre, [=](double) { return w; }, w));
    }
    flecks(ink, rng, int(rng.range(0, 2.5)), {head - .15, y}, .15, .04, .5 * weight * .4);
  }
  return {shape(std::move(ink))};
}

struct Mark final {
  double width, lean, hook, tip, shortest, rough;
};
// One hand-made mark standing near the path, like a quick brush flick: nearly
// straight sides narrowing from a flat, lumpy foot to a blunt, rounded top.
// The mark leans and hooks a little, and feet sit slightly off a common line.
// Built lying along x, then stood up.
std::vector<BrushArtShape> standing_mark(Rng& rng, const Mark& p) {
  const double height = rng.range(p.shortest, 1), w = p.width * rng.range(.7, 1.3);
  const double lean = p.lean * rng.range(-.4, 1), hook = p.hook * rng.range(-1, 1);
  const double foot = .5 - rng.range(0, .1), top = foot - height;
  const auto s = rng.bits();
  const Profile centre = [=](double x) { const double u = (foot - x) / height; return lean * u * height + hook * u * u; };
  const Profile half = [=](double x) {
    const double u = std::clamp((foot - x) / height, 0., 1.);
    return .5 * w * std::lerp(1., p.tip, u) * (1 + .08 * noise(s + 3, x * 3.1));
  };
  std::vector<Contour> ink{worn_band(s, top, foot, p.rough, centre, half, .5 * w * p.tip, .12 * w)};
  // Ink pools where the brush lands, leaving a lump at one or both foot corners.
  for (int i = 0, lumps = int(rng.range(1, 3)); i < lumps; ++i) {
    const double side = rng.unit() < .5 ? -1. : 1., r = w * rng.range(.14, .24);
    const double x = foot - r * rng.range(.8, 1.4);
    ink.push_back(blob({x, centre(x) + side * (half(x) - r * .6)}, r * rng.range(1, 1.6), r, 0, .2, rng.bits(), 20));
  }
  for (auto& contour : ink) {
    for (auto& point : contour) point = {point.y, point.x};
    orient(contour);
  }
  return {shape(std::move(ink))};
}
}  // namespace

std::vector<BrushArtShape> scratchboard(std::uint64_t seed) {
  return scratches(seed, {9, .4, .05, .13, 1, .25, .55, 2});
}

std::vector<BrushArtShape> wood_engraving(std::uint64_t seed) {
  // Fewer, chunkier cuts that break up more and chip harder.
  return scratches(seed, {6, .38, .09, .2, .7, .6, .8, 4});
}

std::vector<BrushArtShape> quick_scratches(std::uint64_t seed) {
  return scratches(seed, {14, .44, .04, .1, .15, .35, .6, 1});
}

std::vector<BrushArtShape> velocity(std::uint64_t seed) {
  constexpr double x0 = -5, x1 = 5, end = x1 - 1.2;
  Rng rng{seed};
  const auto s = rng.bits();
  // The head lands hard with a small bulb, then the weight drains into a long,
  // slightly lifting tail.
  const Profile centre = [=](double x) { const double t = (x - x0) / (x1 - x0); return .04 * noise(s, x * .5) - .06 * t * t; };
  const Profile half = [=](double x) {
    const double t = std::clamp((x - x0) / (end - x0), 0., 1.);
    return .42 * std::pow(1 - t, 1.35) * (1 + .14 * std::exp(-t * 14));
  };
  std::vector<Contour> body{worn_band(s + 3, x0, end, .5, centre, half, .03)};
  // Speed streaks split off the drying tail and run on past it.
  std::vector<Contour> streaks;
  for (int i = 0; i < 4; ++i) {
    const double a = rng.range(x0 + 3.5, end - 1.2), b = std::min(x1 - .05, end + rng.range(-.4, 1.1));
    const double y = rng.range(-.8, .8) * half(a), w = rng.range(.015, .03);
    const Profile line = [=](double x) { return centre(x) + y * (1 - .4 * (x - a) / (b - a)); };
    const Profile thin = [=](double x) { return w * (1 - .5 * std::clamp((x - a) / (b - a), 0., 1.)); };
    streaks.push_back(worn_band(rng.bits(), a, b, .5, line, thin, .5 * w));
  }
  flecks(streaks, rng, 7, {end, centre(end)}, 1, .2, .025);
  return {shape(std::move(body)), shape(std::move(streaks))};
}

std::vector<BrushArtShape> shaky_liner(std::uint64_t seed) {
  constexpr double x0 = -5, x1 = 5;
  Rng rng{seed};
  const auto s = rng.bits();
  // A blunt landing, a nervous wobbling body and a dragged, thinning exit.
  const Profile centre = [=](double x) { return .07 * noise(s, x * .9, 2) + .03 * noise(s + 9, x * 4.3); };
  const Profile half = [=](double x) {
    const double exit = std::pow(std::clamp((x1 - x) / 1.6, 0., 1.), .8);
    return .3 * exit * (1 + .3 * noise(s + 5, x * 1.3, 2));
  };
  std::vector<Contour> body{worn_band(s + 1, x0, x1, .7, centre, half, .1)};
  std::vector<Contour> specks;
  flecks(specks, rng, 5, {x1 - .4, centre(x1 - .4)}, .5, .3, .06);
  return {shape(std::move(body)), shape(std::move(specks))};
}

std::vector<BrushArtShape> nervous_brushpen(std::uint64_t seed) {
  constexpr double x0 = -5, x1 = 5, peak = .28;
  Rng rng{seed};
  const auto s = rng.bits();
  // The swell sits early and the belly bulges to one side, so the lower edge
  // runs nearly straight while the upper edge rounds over into a fine, round end.
  const Profile swell = [=](double x) {
    const double t = std::clamp((x - x0) / (x1 - x0), 0., 1.);
    const double f = t < peak ? std::pow(t / peak, .55) : std::pow((1 - t) / (1 - peak), 1.7);
    return .42 * f * (1 + .1 * noise(s + 2, x * 1.7));
  };
  const Profile centre = [=](double x) { return .35 * swell(x) - .06 + .02 * noise(s, x * .7); };
  std::vector<Contour> body{worn_band(s + 1, x0, x1, .4, centre, swell, .035)};
  return {shape(std::move(body))};
}

std::vector<BrushArtShape> hatch_mark(std::uint64_t seed) {
  Rng rng{seed};
  return standing_mark(rng, {.13, .1, .05, .4, .5, .3});
}

std::vector<BrushArtShape> thorn(std::uint64_t seed) {
  Rng rng{seed};
  return standing_mark(rng, {.34, .18, .08, .18, .55, .3});
}

std::vector<BrushArtShape> ink_dash(std::uint64_t seed) {
  Rng rng{seed};
  const double a = -.8, b = rng.range(.2, .8), weight = rng.range(.13, .22);
  const auto s = rng.bits();
  // Each dash presses down at its start and lifts off thinner, like a hand-inked dash.
  const Profile centre = [=](double x) { return .03 * noise(s, x * 2.1); };
  const Profile half = [=](double x) {
    const double t = std::clamp((x - a) / (b - a), 0., 1.);
    return weight * std::pow(1 - t, .6) * (1 + .15 * noise(s + 4, x * 3));
  };
  std::vector<Contour> ink{worn_band(s + 1, a, b, .6, centre, half, .45 * weight, .6 * weight)};
  flecks(ink, rng, int(rng.range(0, 2.5)), {b - .1, 0}, .15, .12, .03);
  return {shape(std::move(ink))};
}
}  // namespace vecto::core::brush_art
