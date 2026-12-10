#pragma once
// Per-point evaluation of Field-driven primitive targets (PrimitivePointFields).
// Every output point is computed from the values read at its un-driven position, so
// points shared by neighbours, and the ends of closed curves, always agree.
#include "primitive_geometry_helpers.hpp"
#include "vecto/core/document_properties.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::core {

// A curve span splits while it misses the curve by more than this (primitive-local
// units) at a quarter, half or three quarters, at most 4096 times per span. Splits
// gather only where the values bend, such as the corners of a remap.
inline constexpr double kPointFieldTolerance = 0.05;
inline constexpr int kPointFieldMaxDepth = 12;
// Spans shorter than this (primitive-local units) do not split, so even a noisy or
// hard-edged Field adds at most one span per this length of outline.
inline constexpr double kPointFieldMinSpan = 0.25;
// Parameter step, as a fraction of a span, that differences how the read values
// change along a curve; tangents add that change to the curve's own slope. Small, so
// a slope next to a corner of the values does not straddle it.
inline constexpr double kPointFieldDifferenceStep = 1.0 / 65536.0;

// A copy for repeated per-point writes, without the Field layers it never reads.
[[nodiscard]] PrimitiveIntent point_scratch(const PrimitiveIntent& primitive);
// Bounds of every point and handle.
void update_point_field_bounds(CanonicalPath& path);

// Cubic Hermite spans through `at(t, side)` -> {point, d/dt} over [t0, t1] in
// `segments` spans, starting with `start` (move or line) when given. The slope is taken
// on `side` of t (+1 after it, -1 before it), toward the inside of the span it serves,
// so a corner in the values stays a corner; side 0 needs only the point. A span splits while it misses the curve at
// a quarter, half or three quarters: curves gain points where the values vary and
// follow their remap exactly, straight where it is straight.
template <class At>
void append_adaptive_hermite(CanonicalPath& path, At&& at, double t0, double t1, std::uint32_t segments,
                             std::optional<PathVerb> start, int max_depth = kPointFieldMaxDepth) {
  const auto span = [&](auto& self, double ta, const std::pair<Point, Point>& a, double tb,
                        const std::pair<Point, Point>& b, int depth) -> void {
    const double dt = tb - ta;
    const auto missed = [&](double u) {
      const double u2 = u * u, u3 = u2 * u;
      const double h00 = 2 * u3 - 3 * u2 + 1, h10 = (u3 - 2 * u2 + u) * dt, h01 = -2 * u3 + 3 * u2, h11 = (u3 - u2) * dt;
      const Point fit{h00 * a.first.x + h10 * a.second.x + h01 * b.first.x + h11 * b.second.x,
                      h00 * a.first.y + h10 * a.second.y + h01 * b.first.y + h11 * b.second.y};
      const Point actual = at(ta + dt * u, 0).first;
      return std::hypot(fit.x - actual.x, fit.y - actual.y) > kPointFieldTolerance;
    };
    const bool long_enough = std::hypot(b.first.x - a.first.x, b.first.y - a.first.y) > kPointFieldMinSpan;
    if (depth < max_depth && long_enough && (missed(0.5) || missed(0.25) || missed(0.75))) {
      const double tm = (ta + tb) * 0.5;
      self(self, ta, a, tm, at(tm, -1), depth + 1);
      self(self, tm, at(tm, 1), tb, b, depth + 1);
      return;
    }
    path.elements.push_back({PathVerb::cubic,
        {{{a.first.x + a.second.x * dt / 3.0, a.first.y + a.second.y * dt / 3.0},
          {b.first.x - b.second.x * dt / 3.0, b.first.y - b.second.y * dt / 3.0}, b.first}}});
  };
  if (start) path.elements.push_back({*start, {{at(t0, 1).first, {}, {}}}});
  segments = std::max<std::uint32_t>(segments, 1);
  for (std::uint32_t index = 1; index <= segments; ++index) {
    const double ta = t0 + (t1 - t0) * (index - 1) / segments;
    const double tb = t0 + (t1 - t0) * index / segments;
    span(span, ta, at(ta, 1), tb, at(tb, -1), 0);
  }
}

// A curve point with its slope plus how the read values change along it: `piece(t,
// read_t)` is the point at t built with the values read at read_t. The change is
// differenced on `side` of t (kept inside [low, high]) and is zero where values are
// uniform; side 0 skips it, for a point alone.
template <class Piece>
std::pair<Point, Point> with_value_change(Piece&& piece, double t, int side, double step, double low, double high) {
  auto result = piece(t, t);
  if (side == 0) return result;
  if (t + side * step > high || t + side * step < low) side = -side;
  const auto ahead = piece(t, t + side * step);
  result.second.x += (ahead.first.x - result.first.x) / (side * step);
  result.second.y += (ahead.first.y - result.first.y) / (side * step);
  return result;
}

// A parametric curve `sample(values, t)` -> {point, d/dt}. Each sample reads the
// values at its un-driven point `sample(primitive, t).first`. The tangent adds how
// the read values change along the curve (a forward difference, zero where they are
// uniform) to the curve's own slope, so driven spans follow the curve instead of
// bulging between samples.
template <class Sample>
void append_point_field_curve(CanonicalPath& path, const PrimitiveIntent& primitive,
                              const PrimitivePointFields& fields, Sample sample, double t0, double t1,
                              std::uint32_t segments, std::optional<PathVerb> start = PathVerb::move) {
  auto values = point_scratch(primitive);
  const double step = (t1 - t0) / std::max<std::uint32_t>(segments, 1) * kPointFieldDifferenceStep;
  // Curves are analytic and periodic past their ends, so the difference needs no clamp.
  const auto piece = [&](double t, double read_t) {
    fields.apply(values, sample(primitive, read_t).first);
    return sample(values, t);
  };
  append_adaptive_hermite(path, [&](double t, int side) {
    return with_value_change(piece, t, side, step, -1e300, 1e300);
  }, t0, t1, segments, start, fields.smooth ? kPointFieldMaxDepth : 0);
}

// Smooth polyline: corner `i` is `vertex(values, i)` rounded by `radius(values, i)`,
// and every point along the edges and fillets between corners reads its own values
// with `read(un_driven_point)` (valid until the next read). Edges bend with the
// values while corners keep their break; `rounding` adds the fillets.
template <class Read, class Vertex, class Radius>
CanonicalPath smooth_point_polyline(const std::vector<Point>& rest, const std::vector<double>& rest_radii, bool closed,
                                    bool rounding, Read read, Vertex vertex, Radius radius) {
  CanonicalPath path;
  const std::size_t count = rest.size();
  if (count < (closed ? 3u : 2u)) return path;
  const auto wrap = [count](std::size_t index, int offset) { return (index + count + offset) % count; };
  const auto corner_at = [&](auto&& point_of, auto&& radius_of, std::size_t index) {
    const bool end = !closed && (index == 0 || index + 1 == count);
    return round_corner(point_of(wrap(index, -1)), point_of(index), point_of(wrap(index, 1)), end ? 0.0 : radius_of(index));
  };
  std::vector<RoundedCorner> corners(count);
  for (std::size_t index = 0; index < count; ++index)
    corners[index] = corner_at([&](std::size_t k) { return rest[k]; }, [&](std::size_t k) { return rest_radii[k]; }, index);
  // The driven corner `index` with the values read at `at`.
  const auto driven = [&](Point at, std::size_t index) {
    const auto& values = read(at);
    return corner_at([&](std::size_t k) { return vertex(values, k); }, [&](std::size_t k) { return radius(values, k); }, index);
  };
  const auto cubic = [](Point p0, const RoundedCorner& corner, double t) {
    const double u = 1.0 - t;
    const auto blend = [&](double a, double b, double c, double d) {
      return u * u * u * a + 3.0 * u * u * t * b + 3.0 * u * t * t * c + t * t * t * d;
    };
    const auto slope = [&](double a, double b, double c, double d) {
      return 3.0 * (u * u * (b - a) + 2.0 * u * t * (c - b) + t * t * (d - c));
    };
    const auto [c1, c2, p3] = std::array{corner.control_in, corner.control_out, corner.outgoing};
    return std::pair{Point{blend(p0.x, c1.x, c2.x, p3.x), blend(p0.y, c1.y, c2.y, p3.y)},
                     Point{slope(p0.x, c1.x, c2.x, p3.x), slope(p0.y, c1.y, c2.y, p3.y)}};
  };
  const auto edge = [&](std::size_t from, std::size_t to) {
    const Point a = corners[from].outgoing, b = corners[to].incoming;
    return [&, from, to, a, b](double t, double read_t) {
      const Point rest_point{a.x + (b.x - a.x) * read_t, a.y + (b.y - a.y) * read_t};
      const auto start = driven(rest_point, from).outgoing;
      const auto end = driven(rest_point, to).incoming;
      return std::pair{Point{start.x + (end.x - start.x) * t, start.y + (end.y - start.y) * t},
                       Point{end.x - start.x, end.y - start.y}};
    };
  };
  const auto fillet = [&](std::size_t index) {
    return [&, index](double t, double read_t) {
      const auto rest_point = cubic(corners[index].incoming, corners[index], read_t).first;
      const auto corner = driven(rest_point, index);
      return cubic(corner.incoming, corner, t);
    };
  };
  const auto append = [&](auto&& piece) {
    append_adaptive_hermite(path, [&](double t, int side) {
      return with_value_change(piece, t, side, kPointFieldDifferenceStep, 0.0, 1.0);
    }, 0.0, 1.0, 1, std::nullopt);
  };
  const auto first = closed ? edge(count - 1, 0) : edge(0, 1);
  path.elements.push_back({PathVerb::move, {{first(0.0, 0.0).first, {}, {}}}});
  for (std::size_t index = closed ? 0 : 1; index < count; ++index) {
    append(edge(wrap(index, -1), index));
    const bool end = !closed && index + 1 == count;
    if (end || !rounding || (!corners[index].rounded && !driven(rest[index], index).rounded)) continue;
    append(fillet(index));
  }
  if (closed) path.elements.push_back({PathVerb::close, {}});
  return path;
}

// A rounded polyline whose corner `i` is `vertex(values, i)` with radius
// `radius(values, i)`, read at the un-driven corner `rest[i]`. Smooth also bends the
// edges between corners (smooth_point_polyline); Fast keeps them straight.
template <class Vertex, class Radius>
CanonicalPath per_point_polyline(const PrimitiveIntent& primitive, const PrimitivePointFields& fields,
                                 const std::vector<Point>& rest, Vertex vertex, Radius radius, bool closed = true) {
  auto values = point_scratch(primitive);
  std::vector<double> radii(rest.size());
  if (fields.smooth) {
    for (std::size_t index = 0; index < rest.size(); ++index) radii[index] = std::max(0.0, radius(primitive, index));
    const bool rounding = std::ranges::any_of(radii, [](double r) { return r > 0.0; }) ||
        fields.drives(kPrimitiveCornerRadius) || fields.drives(kPrimitiveInnerCornerRadius);
    return smooth_point_polyline(rest, radii, closed, rounding,
        [&](Point at) -> const PrimitiveIntent& { fields.apply(values, at); return values; },
        vertex, [&](const PrimitiveIntent& read, std::size_t index) { return std::max(0.0, radius(read, index)); });
  }
  std::vector<Point> vertices(rest.size());
  for (std::size_t index = 0; index < rest.size(); ++index) {
    fields.apply(values, rest[index]);
    vertices[index] = vertex(values, index);
    radii[index] = std::max(0.0, radius(values, index));
  }
  return make_rounded_polyline(vertices, radii, closed);
}

// Shapes built from a fixed sequence of elements (Capsule, Heart, Teardrop, Cloud):
// each un-driven point maps to the same element and parameter of the shape built
// with the values read there, and cubics split while the mapped curve bends away. A
// point whose shape has other elements keeps its un-driven position.
[[nodiscard]] CanonicalPath per_point_elements(const PrimitiveIntent& primitive, const PrimitivePointFields& fields);

}  // namespace vecto::core
