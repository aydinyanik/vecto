#include "brush_preset_art.hpp"
#include "brush_preset_geometry.hpp"

// Natural-media artwork: stretched art brushes whose texture is real vector
// geometry (bristle streaks, paper-tooth holes, pigment pools), not stamped circles.
namespace vecto::core::brush_art {
using namespace geometry;
namespace {
struct Bristles final {
  int count;
  double length, spread, dry_from, touchdown, fray, fray_edge;
  double thin, thick, wet_start, wet_end, tail;
  double tail_narrow = 1;
};
// Overlapping bristle ribbons: solid where the brush is loaded, separating into
// streaks through the body and fraying into broken, uneven hairs at the tail.
std::vector<Contour> bristle_stroke(std::uint64_t seed, const Bristles& p) {
  const double x0 = -p.length / 2, x1 = p.length / 2, dry = x0 + p.dry_from * p.length;
  Rng rng{seed};
  std::vector<Contour> bristles;
  // Bristles clump into groups that share an offset and paint load.
  double clump_shift{}, clump_load{1};
  for (int i = 0, clump_left = 0; i < p.count; ++i) {
    if (clump_left-- <= 0) { clump_left = int(rng.range(2, 5)); clump_shift = rng.range(-.012, .012); clump_load = rng.range(.75, 1.25); }
    const double v = (i + .5) / p.count * 2 - 1, edge = std::abs(v);
    const double y = p.spread * v + clump_shift + rng.range(-.006, .006);
    const double start = x0 + p.touchdown * (1 - std::sqrt(std::max(0., 1 - v * v))) + rng.range(0, .12);
    const double end = x1 - rng.range(0, p.fray) - p.fray_edge * edge * edge * rng.range(.4, 1);
    const double thickness = rng.range(p.thin, p.thick) * clump_load;
    const auto streak = rng.bits();
    double x = start;
    while (x < end - .05) {
      // First breaks spread widely before and after the dry zone, so the streaky
      // part never starts along one visible line.
      double stop = x < dry - .4 ? std::min(end, std::max(x + .5, dry + rng.range(-1.8, .6))) : std::min(end, x + rng.range(.25, 1.4));
      if (end - stop < .15) stop = end;
      const double a = x, b = stop;
      const bool first = a == start, last = b == end;
      const auto half = [=, &p](double at) {
        const double wet = std::lerp(p.wet_start, p.wet_end, smoothstep(x0 + .1 * p.length, x1, at));
        const double grain = .72 + .28 * noise(streak, at * 3.1, 2);
        const double in = std::clamp((at - a) / (first ? .06 : .12), 0., 1.);
        const double out = std::clamp((b - at) / (last ? p.tail : .12), 0., 1.);
        // Loaded bristles swell and overlap into solid paint, then thin gradually
        // toward the dry zone, so streaks open up without any visible boundary.
        const double load = 1 + 1.1 * (1 - smoothstep(x0 + .12 * p.length, dry, at));
        return .5 * thickness * wet * load * grain * std::sqrt(std::min(in, out));
      };
      const auto centre = [=, &p](double at) {
        return y * std::lerp(1., p.tail_narrow, smoothstep(x0, x1, at)) + .007 * noise(streak + 5, at * 1.7);
      };
      bristles.push_back(band(a, b, .07, [=](double at) { return centre(at) + half(at); },
                              [=](double at) { return centre(at) - half(at); }));
      // Gaps start as slivers and widen toward the tail.
      x = stop + rng.range(.04, .22) * (.3 + 2.7 * smoothstep(dry - 1.8, x1, stop));
    }
  }
  return bristles;
}

struct Grain final {
  double length, core, start_cap, end_cap;
  bool pointed;
  int holes;
  double hole_bias, hole_small, hole_large, hole_grow;
  int fragments;
  double zone, alpha, rough, fragment_scale;
};
// A mostly solid core pierced by paper-tooth holes (biased toward the edge by
// hole_bias), whose edge dissolves into drag-stretched fragments.
std::vector<BrushArtShape> grain_stroke(std::uint64_t seed, const Grain& p) {
  const double x0 = -p.length / 2, x1 = p.length / 2;
  Rng rng{seed};
  const auto top_seed = rng.bits(), bottom_seed = rng.bits();
  const auto envelope = [=, &p](double x) {
    const double start = std::clamp((x - x0) / p.start_cap, 0., 1.), end = std::clamp((x1 - x) / p.end_cap, 0., 1.);
    if (p.pointed) return std::pow(start, .8) * std::pow(end, .8);
    return std::sqrt(1 - (1 - start) * (1 - start)) * std::sqrt(1 - (1 - end) * (1 - end));
  };
  const auto edge = [=, &p](std::uint64_t s, double x) {
    return envelope(x) * (p.core + .03 * noise(s, x * 1.3) - p.rough * std::abs(noise(s + 3, x * 18, 3)));
  };
  const auto top = [=](double x) { return edge(top_seed, x); };
  const auto bottom = [=](double x) { return -edge(bottom_seed, x); };
  std::vector<Contour> body{band(x0, x1, .025, top, bottom)};
  std::vector<std::pair<Point, Point>> holes;
  for (int attempt = 0; attempt < p.holes * 12 && int(holes.size()) < p.holes; ++attempt) {
    const double x = rng.range(x0 + .2, x1 - .3), side = rng.unit() < .5 ? 1. : -1.;
    const double f = std::pow(rng.unit(), p.hole_bias);
    const double rx = rng.range(p.hole_small, p.hole_large + p.hole_grow * f), ry = rx * rng.range(.35, .7);
    const double limit = (side > 0 ? top(x) : -bottom(x)) - ry - .006;
    const Point centre{x, side * f * limit};
    if (limit <= 0 || std::ranges::any_of(holes, [&](const auto& other) {
          return std::abs(centre.x - other.first.x) < rx + other.second.x + .004 &&
                 std::abs(centre.y - other.first.y) < ry + other.second.y + .004;
        })) continue;
    holes.push_back({centre, {rx, ry}});
    body.push_back(blob(centre, rx, ry, rng.range(-.4, .4), .6, rng.bits(), 9));  // irregular, not lens-shaped
  }
  std::vector<Contour> fragments;
  for (int i = 0; i < p.fragments; ++i) {
    const double x = rng.range(x0 + .15, x1 - .25), side = rng.unit() < .5 ? 1. : -1.;
    const double d = p.zone * std::pow(rng.unit(), 1.7), fade = 1 - d / p.zone;
    const double rx = p.fragment_scale * rng.range(.012, .03 + .07 * fade);
    const double ry = p.fragment_scale * rng.range(.005, .01 + .016 * fade);
    const double y = side * ((side > 0 ? top(x) : -bottom(x)) + d * envelope(x) - ry * .5);
    fragments.push_back(blob({x, y}, rx, ry, rng.range(-.12, .12), .35, rng.bits(), 6));
  }
  std::vector<BrushArtShape> shapes{shape(std::move(body), p.alpha, true)};
  if (!fragments.empty()) shapes.push_back(shape(std::move(fragments), p.alpha));  // empty shapes are invalid art
  return shapes;
}
}  // namespace

std::vector<BrushArtShape> dry_brush(std::uint64_t seed) {
  return {shape(bristle_stroke(seed, {30, 9, .46, .6, .42, 1.1, 1.7, .016, .034, 1.9, .75, .55}))};
}

std::vector<BrushArtShape> sumi_stroke(std::uint64_t seed) {
  // A wet, heavy landing that thins as the ink runs out into broken streaks.
  auto contours = bristle_stroke(seed, {40, 9, .46, .72, .5, 1.4, 1.2, .018, .034, 2.4, 1.1, .6, .78});
  contours.push_back(blob({-4.5 + .48, 0}, .5, .5, 0, .06, seed + 1, 48));
  return {shape(std::move(contours))};
}

std::vector<BrushArtShape> gouache_flat(std::uint64_t seed) {
  return {shape(bristle_stroke(seed, {36, 8, .47, .82, .05, .7, .8, .02, .034, 2.6, 1.7, .35}))};
}

std::vector<BrushArtShape> brush_swash(std::uint64_t seed) {
  return {shape(bristle_stroke(seed, {44, 10, .47, .62, .35, 2.2, 1.8, .018, .034, 2.8, 1.3, .7, .9}))};
}

std::vector<BrushArtShape> charcoal(std::uint64_t seed) {
  return grain_stroke(seed, {8, .33, .3, .45, false, 120, .45, .008, .02, .025, 900, .17, 1, .02, 1});
}

std::vector<BrushArtShape> soft_pastel(std::uint64_t seed) {
  return grain_stroke(seed, {8, .32, .35, .5, false, 150, .8, .008, .02, .02, 1100, .16, .9, .025, .7});
}

std::vector<BrushArtShape> crayon(std::uint64_t seed) {
  // The paper texture supplies the speckle; the outline adds a rough edge and a
  // few small flecks.
  return grain_stroke(seed, {8, .49, .25, .35, false, 0, 1, .008, .02, .01, 0, .06, 1, .02, .45});
}

std::vector<BrushArtShape> graphite(std::uint64_t seed) {
  return grain_stroke(seed, {10, .4, .9, 1.6, true, 200, .7, .005, .012, .008, 300, .06, .9, .01, .6});
}

std::vector<BrushArtShape> watercolor(std::uint64_t seed) {
  // Translucent pigment layers: a wavy wash, darker pools where the water edge
  // dried, a soft bloom at the end and a little granulation inside.
  constexpr double length = 9, x0 = -length / 2, x1 = length / 2;
  Rng rng{seed};
  const auto s1 = rng.bits(), s2 = rng.bits(), s3 = rng.bits();
  const auto envelope = [=](double x) {
    const double start = std::clamp((x - x0) / .5, 0., 1.), end = std::clamp((x1 - x) / .8, 0., 1.);
    return std::sqrt(1 - (1 - start) * (1 - start)) * std::sqrt(1 - (1 - end) * (1 - end));
  };
  const auto edge = [=](std::uint64_t s, double x) {
    return envelope(x) * (.42 + .05 * noise(s, x * .9) + .015 * noise(s + 1, x * 6, 2));
  };
  const auto top = [=](double x) { return edge(s1, x); };
  const auto bottom = [=](double x) { return -edge(s2, x); };
  const auto pool = [=](std::uint64_t s, double x) { return envelope(x) * (.025 + .03 * (.5 + .5 * noise(s, x * 2))); };
  std::vector<BrushArtShape> shapes;
  shapes.push_back(shape({band(x0, x1, .03, top, bottom)}, .26));
  // Extra washes wander inside the stroke, so overlaps read as uneven pigment.
  for (int layer = 0; layer < 2; ++layer) {
    const auto s = rng.bits();
    const double inset = .15 + .12 * layer;
    const double a = x0 + .25 + layer * .4, b = x1 - .35 - layer * .6;
    // Round the wash ends so no layer shows a straight cut edge.
    // Rounded (quarter-circle) ends instead of pointed lens tips.
    const auto fade = [=](double x) {
      const double t = std::min(std::clamp((x - a) / .35, 0., 1.), std::clamp((b - x) / .35, 0., 1.));
      return std::sqrt(std::max(0., 1 - (1 - t) * (1 - t)));
    };
    // Backruns wander and swell irregularly instead of nesting as even ovals.
    const auto centre = [=](double x) { return .5 * (top(x) + bottom(x)) + .09 * noise(s, x * .6, 2); };
    const auto half = [=](double x) {
      return .5 * (top(x) - bottom(x)) * (1 - inset) * fade(x) * (.72 + .38 * (.5 + .5 * noise(s + 2, x * .9, 3)));
    };
    shapes.push_back(shape({band(a, b, .03, [=](double x) { return centre(x) + half(x); },
        [=](double x) { return centre(x) - half(x); })}, .09));
  }
  shapes.push_back(shape({band(x0, x1, .03, top, [=](double x) { return top(x) - pool(s3, x); }),
                          band(x0, x1, .03, [=](double x) { return bottom(x) + pool(s3 + 5, x); }, bottom)}, .32));
  std::vector<Contour> specks;
  for (int i = 0; i < 160; ++i) {
    const double x = rng.range(x0 + .3, x1 - .4), r = rng.range(.006, .018);
    const double y = rng.range(bottom(x) + .05, top(x) - .05);
    specks.push_back(blob({x, y}, r, r * rng.range(.6, 1), rng.range(0, pi), .3, rng.bits(), 6));
  }
  shapes.push_back(shape(std::move(specks), .22));
  return shapes;
}

}  // namespace vecto::core::brush_art
