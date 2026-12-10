#pragma once
#include "vecto/core/brush.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <vector>

// Shared deterministic geometry for the built-in brush artwork generators.
namespace vecto::core::brush_art::geometry {
using Contour = std::vector<Point>;
inline constexpr double pi = std::numbers::pi;

struct Rng final {
  std::uint64_t state;
  std::uint64_t bits() {
    std::uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
  }
  double unit() { return double(bits() >> 11) * 0x1.0p-53; }
  double range(double low, double high) { return std::lerp(low, high, unit()); }
};
inline double hashed(std::uint64_t seed, std::int64_t cell) {
  return Rng{seed * 0x2545f4914f6cdd1dULL + std::uint64_t(cell)}.range(-1, 1);
}
// Smooth 1D value noise in [-1, 1]; octaves add finer, weaker detail.
inline double plain_noise(std::uint64_t seed, double t, int octaves = 1) {
  double sum{}, weight{}, amplitude{1}, frequency{1};
  for (int octave = 0; octave < octaves; ++octave) {
    const double x = t * frequency, cell = std::floor(x), f = x - cell;
    const double s = f * f * (3 - 2 * f);
    sum += amplitude * std::lerp(hashed(seed + octave, std::int64_t(cell)), hashed(seed + octave, std::int64_t(cell) + 1), s);
    weight += amplitude; amplitude *= .5; frequency *= 2.03;
  }
  return sum / weight;
}
// Noise with a slow, irregular warp of its sampling position and a faint extra
// octave, so edges wobble without the even wavelength of plain value noise.
inline double noise(std::uint64_t seed, double t, int octaves = 1) {
  const double warped = t + .45 * plain_noise(seed + 101, t * .37 + 3.1, 2);
  return .88 * plain_noise(seed, warped, octaves) + .12 * plain_noise(seed + 57, warped * 3.7 + 1.9);
}
inline double smoothstep(double a, double b, double x) {
  const double t = std::clamp((x - a) / (b - a), 0., 1.);
  return t * t * (3 - 2 * t);
}
// Nonzero unions need every contour wound the same way.
inline void orient(Contour& contour) {
  double area{};
  for (std::size_t i = 0; i < contour.size(); ++i) {
    const auto a = contour[i], b = contour[(i + 1) % contour.size()];
    area += a.x * b.y - b.x * a.y;
  }
  if (area < 0) std::ranges::reverse(contour);
}
inline Contour blob(Point centre, double rx, double ry, double rotation, double roughness, std::uint64_t seed, int count) {
  Contour result;
  const double c = std::cos(rotation), s = std::sin(rotation);
  for (int i = 0; i < count; ++i) {
    const double a = 2 * pi * i / count;
    // Sampling noise on a circle keeps the outline closed without a seam.
    const double r = 1 + roughness * noise(seed, 3 + 1.3 * std::cos(a), 2) + roughness * noise(seed + 9, 3 + 1.3 * std::sin(a), 2);
    const double x = std::cos(a) * rx * r, y = std::sin(a) * ry * r;
    result.push_back({centre.x + c * x - s * y, centre.y + s * x + c * y});
  }
  orient(result);
  return result;
}
// A band between two edge functions, sampled from x0 to x1.
inline Contour band(double x0, double x1, double step, const std::function<double(double)>& top,
             const std::function<double(double)>& bottom) {
  Contour result;
  const int count = std::max(2, int(std::ceil((x1 - x0) / step)));
  for (int i = 0; i <= count; ++i) { const double x = std::lerp(x0, x1, double(i) / count); result.push_back({x, top(x)}); }
  for (int i = count; i >= 0; --i) { const double x = std::lerp(x0, x1, double(i) / count); result.push_back({x, bottom(x)}); }
  orient(result);
  return result;
}
// A thick polyline with round caps; half(i) gives the half width at each vertex.
inline Contour outline(const std::vector<Point>& points, const std::function<double(std::size_t)>& half, int cap = 10) {
  const auto normal = [&](std::size_t i) {
    const auto a = points[i == 0 ? 0 : i - 1], b = points[std::min(points.size() - 1, i + 1)];
    const double dx = b.x - a.x, dy = b.y - a.y, length = std::max(1e-9, std::hypot(dx, dy));
    return Point{-dy / length, dx / length};
  };
  Contour result;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const auto n = normal(i); const double h = half(i);
    result.push_back({points[i].x + n.x * h, points[i].y + n.y * h});
  }
  const auto arc = [&](std::size_t i, double from) {
    const auto n = normal(i); const double h = half(i), base = std::atan2(n.y, n.x) + from;
    for (int k = 1; k < cap; ++k) {
      const double a = base - pi * k / cap;
      result.push_back({points[i].x + std::cos(a) * h, points[i].y + std::sin(a) * h});
    }
  };
  arc(points.size() - 1, 0);
  for (std::size_t i = points.size(); i-- > 0;) {
    const auto n = normal(i); const double h = half(i);
    result.push_back({points[i].x - n.x * h, points[i].y - n.y * h});
  }
  arc(0, pi);
  orient(result);
  return result;
}
inline Contour circle(Point centre, double r, int count = 40) { return blob(centre, r, r, 0, 0, 0, count); }
// Rounds each convex corner of a polygon with an arc of radius r.
inline Contour rounded(const Contour& corners, double r, int segments = 6) {
  Contour result;
  for (std::size_t i = 0; i < corners.size(); ++i) {
    const auto p = corners[i], a = corners[(i + corners.size() - 1) % corners.size()], b = corners[(i + 1) % corners.size()];
    const auto unit = [](Point v) { const double l = std::hypot(v.x, v.y); return Point{v.x / l, v.y / l}; };
    const auto u = unit({a.x - p.x, a.y - p.y}), v = unit({b.x - p.x, b.y - p.y});
    const double half_angle = std::acos(std::clamp(u.x * v.x + u.y * v.y, -1., 1.)) / 2;
    const double inset = r / std::tan(half_angle);
    const Point from{p.x + u.x * inset, p.y + u.y * inset}, to{p.x + v.x * inset, p.y + v.y * inset};
    const auto bisector = unit({u.x + v.x, u.y + v.y});
    const double d = r / std::sin(half_angle);
    const Point centre{p.x + bisector.x * d, p.y + bisector.y * d};
    double start = std::atan2(from.y - centre.y, from.x - centre.x), end = std::atan2(to.y - centre.y, to.x - centre.x);
    double sweep = end - start;
    while (sweep > pi) sweep -= 2 * pi;
    while (sweep < -pi) sweep += 2 * pi;
    for (int k = 0; k <= segments; ++k) {
      const double t = start + sweep * k / segments;
      result.push_back({centre.x + std::cos(t) * r, centre.y + std::sin(t) * r});
    }
  }
  orient(result);
  return result;
}
inline BrushArtShape shape(std::vector<Contour> contours, double alpha = 1, bool even_odd = false) {
  return {std::move(contours), Color{0., 0., 0., alpha}, even_odd};
}
// A thick polyline as a union of segment quads and joint discs; unlike outline()
// it stays correct when the centreline crosses itself.
inline std::vector<Contour> thick_polyline(const std::vector<Point>& points, double half, int joint = 12) {
  std::vector<Contour> result;
  for (std::size_t i = 0; i + 1 < points.size(); ++i) {
    const auto a = points[i], b = points[i + 1];
    const double dx = b.x - a.x, dy = b.y - a.y, length = std::max(1e-9, std::hypot(dx, dy));
    const double nx = -dy / length * half, ny = dx / length * half;
    Contour quad{{a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}};
    orient(quad);
    result.push_back(std::move(quad));
  }
  for (const auto p : points) result.push_back(circle(p, half, joint));
  return result;
}
// A polyline band with mitred joins and square ends perpendicular to the end segments.
inline Contour mitred_band(const std::vector<Point>& points, double half) {
  const auto normal = [&](std::size_t from) {
    const auto a = points[from], b = points[from + 1];
    const double l = std::hypot(b.x - a.x, b.y - a.y);
    return Point{-(b.y - a.y) / l, (b.x - a.x) / l};
  };
  Contour left, right;
  for (std::size_t i = 0; i < points.size(); ++i) {
    Point n;
    double scale = half;
    if (i == 0) n = normal(0);
    else if (i + 1 == points.size()) n = normal(i - 1);
    else {
      const auto a = normal(i - 1), b = normal(i);
      const double l = std::hypot(a.x + b.x, a.y + b.y);
      n = {(a.x + b.x) / l, (a.y + b.y) / l};
      scale = half / (n.x * a.x + n.y * a.y);
    }
    left.push_back({points[i].x + n.x * scale, points[i].y + n.y * scale});
    right.push_back({points[i].x - n.x * scale, points[i].y - n.y * scale});
  }
  left.insert(left.end(), right.rbegin(), right.rend());
  orient(left);
  return left;
}
// Stamps advance by their bounds (never less than one brush width); this spacing
// advances exactly one design period so repeating tiles meet end to end.
inline double pattern_spacing(const std::vector<BrushArtShape>& shapes, double period, double overlap = 1) {
  double extent{};
  for (const auto& s : shapes) for (const auto& c : s.contours) for (const auto p : c) extent = std::max(extent, std::abs(p.x));
  return period / std::max(1., 2 * extent) * overlap;
}
// With Tints colourisation, luminance 0 paints the stroke colour and brighter
// greys paint lighter tints of it.
inline BrushArtShape tint(std::vector<Contour> contours, double luminance, double alpha = 1, bool even_odd = false) {
  return {std::move(contours), Color{luminance, luminance, luminance, alpha}, even_odd};
}
}  // namespace vecto::core::brush_art::geometry
