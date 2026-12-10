#include "curve_interpolation.hpp"

#include "point_math.hpp"
#include "vecto/core/blend_spline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::CurveInterpolation;
using core::PathElement;
using core::PathVerb;
using core::Point;
using point_math::add;
using point_math::length;
using point_math::lerp;
using point_math::midpoint;
using point_math::mul;
using point_math::sub;

constexpr double kMinimumGap = 1.0e-9;
constexpr double kSamePoint = 1.0e-9;

// One source segment as a cubic.
struct SourceSegment final {
  Point start{}, c1{}, c2{}, end{};
  // The element that draws it; the close verb for an implicit closing edge.
  std::size_t element{};
};

struct Contour final {
  std::size_t move{};
  Point start{};
  std::vector<SourceSegment> segments;
  bool closed{};
  // The last segment is the close verb's straight edge.
  bool implicit_close{};
  std::size_t close{};
};

bool same(Point a, Point b) noexcept {
  return std::abs(a.x - b.x) <= kSamePoint && std::abs(a.y - b.y) <= kSamePoint;
}

SourceSegment line_source(Point start, Point end, std::size_t element) {
  return {start, lerp(start, end, 1.0 / 3.0), lerp(start, end, 2.0 / 3.0), end, element};
}

std::vector<Contour> contours_of(const CanonicalPath& path) {
  std::vector<Contour> contours;
  std::optional<Contour> current;
  Point cursor{};
  const auto finish = [&] {
    if (current && !current->segments.empty()) contours.push_back(std::move(*current));
    current.reset();
  };
  for (std::size_t index = 0; index < path.elements.size(); ++index) {
    const auto& element = path.elements[index];
    switch (element.verb) {
      case PathVerb::move:
        finish();
        current = Contour{};
        current->move = index;
        current->start = element.points[0];
        cursor = element.points[0];
        break;
      case PathVerb::line:
        if (current) {
          current->segments.push_back(line_source(cursor, element.points[0], index));
          cursor = element.points[0];
        }
        break;
      case PathVerb::quadratic:
        if (current) {
          const Point control = element.points[0];
          const Point end = element.points[1];
          current->segments.push_back(
              {cursor, lerp(cursor, control, 2.0 / 3.0), lerp(end, control, 2.0 / 3.0), end, index});
          cursor = end;
        }
        break;
      case PathVerb::cubic:
        if (current) {
          current->segments.push_back(
              {cursor, element.points[0], element.points[1], element.points[2], index});
          cursor = element.points[2];
        }
        break;
      case PathVerb::close:
        if (current) {
          if (!same(cursor, current->start)) {
            current->segments.push_back(line_source(cursor, current->start, index));
            current->implicit_close = true;
          }
          current->closed = true;
          current->close = index;
          finish();
        }
        break;
    }
  }
  finish();
  return contours;
}

struct Handles final {
  Point out{}, in{};
};

// Gaps and per-gap slopes between consecutive knots (wrapping when closed).
struct Spacing final {
  std::vector<double> gap;
  std::vector<Point> slope;
};

Spacing spacing_of(const std::vector<Point>& knots, bool closed, bool centripetal) {
  const std::size_t count = knots.size();
  const std::size_t segments = closed ? count : count - 1;
  Spacing result;
  result.gap.resize(segments);
  result.slope.resize(segments);
  for (std::size_t index = 0; index < segments; ++index) {
    const Point delta = sub(knots[(index + 1) % count], knots[index]);
    const double distance = length(delta);
    result.gap[index] = std::max(centripetal ? std::sqrt(distance) : distance, kMinimumGap);
    result.slope[index] = mul(delta, 1.0 / result.gap[index]);
  }
  return result;
}

// Hermite tangents (per unit gap) at each knot become Bézier handles at a third.
std::vector<Handles> hermite_handles(const std::vector<Point>& knots, const Spacing& spacing,
                                     const std::vector<Point>& tangents) {
  const std::size_t count = knots.size();
  std::vector<Handles> handles(spacing.gap.size());
  for (std::size_t index = 0; index < handles.size(); ++index) {
    const std::size_t next = (index + 1) % count;
    const double third = spacing.gap[index] / 3.0;
    handles[index] = {add(knots[index], mul(tangents[index], third)),
                      sub(knots[next], mul(tangents[next], third))};
  }
  return handles;
}

// Centripetal Catmull-Rom: the tangent of the Barry-Goldman curve at each knot,
// with straight (zero-curvature) open ends. Tension scales every tangent down.
std::vector<Handles> smooth_handles(const std::vector<Point>& knots, bool closed,
                                    const std::vector<double>& tension) {
  const std::size_t count = knots.size();
  const auto spacing = spacing_of(knots, closed, true);
  const std::size_t segments = spacing.gap.size();
  // At knot i between gaps `before` and `after`.
  const auto interior = [&](std::size_t before, std::size_t after) {
    const Point across = sub(knots[(after + 1) % count], knots[before]);
    return sub(add(spacing.slope[before], spacing.slope[after]),
               mul(across, 1.0 / (spacing.gap[before] + spacing.gap[after])));
  };
  std::vector<Point> tangents(count);
  if (closed) {
    for (std::size_t index = 0; index < count; ++index)
      tangents[index] = interior((index + count - 1) % count, index);
  } else if (segments == 1) {
    tangents = {spacing.slope.front(), spacing.slope.front()};
  } else {
    for (std::size_t index = 1; index + 1 < count; ++index) tangents[index] = interior(index - 1, index);
    tangents.front() = mul(sub(mul(spacing.slope.front(), 3.0), tangents[1]), 0.5);
    tangents.back() = mul(sub(mul(spacing.slope.back(), 3.0), tangents[count - 2]), 0.5);
  }
  for (std::size_t index = 0; index < count; ++index)
    tangents[index] = mul(tangents[index], 1.0 - std::clamp(tension[index], 0.0, 100.0) / 100.0);
  return hermite_handles(knots, spacing, tangents);
}

// Natural Cubic, Monotone Cubic and Akima solve each axis over chord-length gaps.
std::vector<Handles> spline_handles(const std::vector<Point>& knots, bool closed, core::BlendSpline spline) {
  const auto spacing = spacing_of(knots, closed, false);
  std::vector<double> x_slopes;
  std::vector<double> y_slopes;
  for (const auto slope : spacing.slope) {
    x_slopes.push_back(slope.x);
    y_slopes.push_back(slope.y);
  }
  const auto x = closed ? core::blend_spline_spaced_closed_tangents(x_slopes, spacing.gap, spline)
                        : core::blend_spline_spaced_tangents(x_slopes, spacing.gap, spline);
  const auto y = closed ? core::blend_spline_spaced_closed_tangents(y_slopes, spacing.gap, spline)
                        : core::blend_spline_spaced_tangents(y_slopes, spacing.gap, spline);
  std::vector<Point> tangents(knots.size());
  for (std::size_t index = 0; index < tangents.size() && index < x.size() && index < y.size(); ++index)
    tangents[index] = {x[index], y[index]};
  return hermite_handles(knots, spacing, tangents);
}

// Uniform cubic B-spline with the knots as its control polygon, converted to
// Bézier segments exactly. Open ends reflect a phantom control point so the
// curve still starts and ends on the end knots.
std::vector<Point> b_spline_anchors(const std::vector<Point>& knots, bool closed) {
  const std::size_t count = knots.size();
  std::vector<Point> anchors = knots;
  for (std::size_t index = 0; index < count; ++index) {
    if (!closed && (index == 0 || index + 1 == count)) continue;
    const Point before = knots[(index + count - 1) % count];
    const Point after = knots[(index + 1) % count];
    anchors[index] = mul(add(add(before, after), mul(knots[index], 4.0)), 1.0 / 6.0);
  }
  return anchors;
}

std::vector<Handles> third_handles(const std::vector<Point>& knots, bool closed) {
  const std::size_t count = knots.size();
  std::vector<Handles> handles(closed ? count : count - 1);
  for (std::size_t index = 0; index < handles.size(); ++index) {
    const Point next = knots[(index + 1) % count];
    handles[index] = {lerp(knots[index], next, 1.0 / 3.0), lerp(knots[index], next, 2.0 / 3.0)};
  }
  return handles;
}

PathElement cubic(Point c1, Point c2, Point end) {
  return {PathVerb::cubic, {c1, c2, end}};
}

PathElement line(Point end) {
  return {PathVerb::line, {end}};
}

// Step: a horizontal then a vertical edge through the corner (end.x, start.y).
// The source splits at its middle so each half blends toward one edge.
void append_step(std::vector<PathElement>& output, const SourceSegment& source, double start_weight,
                 double end_weight) {
  const Point start = source.start;
  const Point end = source.end;
  const double middle_weight = 0.5 * (start_weight + end_weight);
  const bool full = start_weight >= 1.0 && end_weight >= 1.0;
  if (std::abs(end.x - start.x) <= kSamePoint || std::abs(end.y - start.y) <= kSamePoint) {
    if (full) {
      output.push_back(line(end));
      return;
    }
    output.push_back(cubic(lerp(source.c1, lerp(start, end, 1.0 / 3.0), start_weight),
                           lerp(source.c2, lerp(start, end, 2.0 / 3.0), end_weight), end));
    return;
  }
  const Point corner{end.x, start.y};
  if (full) {
    output.push_back(line(corner));
    output.push_back(line(end));
    return;
  }
  const Point ab = midpoint(start, source.c1);
  const Point bc = midpoint(source.c1, source.c2);
  const Point cd = midpoint(source.c2, end);
  const Point abc = midpoint(ab, bc);
  const Point bcd = midpoint(bc, cd);
  const Point middle = midpoint(abc, bcd);
  output.push_back(cubic(lerp(ab, lerp(start, corner, 1.0 / 3.0), start_weight),
                         lerp(abc, lerp(start, corner, 2.0 / 3.0), middle_weight),
                         lerp(middle, corner, middle_weight)));
  output.push_back(cubic(lerp(bcd, lerp(corner, end, 1.0 / 3.0), middle_weight),
                         lerp(cd, lerp(corner, end, 2.0 / 3.0), end_weight), end));
}

using Replacements = std::vector<std::optional<std::vector<PathElement>>>;

void rebuild_contour(const CanonicalPath& path, const Contour& contour,
                     const core::CurveInterpolationIntent& settings, const CurveInterpolationFields& fields,
                     Replacements& replacements) {
  const auto mode = settings.mode;
  const auto& segments = contour.segments;
  std::vector<Point> knots;
  for (const auto& segment : segments) knots.push_back(segment.start);
  if (!contour.closed) knots.push_back(segments.back().end);
  const std::size_t count = knots.size();
  if (contour.closed && count < 3) return;
  const auto element_of = [&](std::size_t knot) {
    return knot == 0 ? contour.move : segments[knot - 1].element;
  };
  std::vector<double> weights(count);
  std::vector<double> tension(count, settings.tension);
  for (std::size_t knot = 0; knot < count; ++knot) {
    const double strength = fields.strength ? fields.strength(knots[knot], element_of(knot)) : settings.strength;
    weights[knot] = std::clamp(strength / 100.0, 0.0, 1.0);
    if (fields.tension && mode == CurveInterpolation::smooth)
      tension[knot] = fields.tension(knots[knot], element_of(knot));
  }
  std::vector<Point> anchors = knots;
  std::vector<Handles> handles;
  switch (mode) {
    case CurveInterpolation::keep:
    case CurveInterpolation::step:
      break;
    case CurveInterpolation::linear:
      handles = third_handles(knots, contour.closed);
      break;
    case CurveInterpolation::smooth:
      handles = smooth_handles(knots, contour.closed, tension);
      break;
    case CurveInterpolation::natural_cubic:
      handles = spline_handles(knots, contour.closed, core::BlendSpline::cubic);
      break;
    case CurveInterpolation::monotone:
      handles = spline_handles(knots, contour.closed, core::BlendSpline::monotone);
      break;
    case CurveInterpolation::akima:
      handles = spline_handles(knots, contour.closed, core::BlendSpline::akima);
      break;
    case CurveInterpolation::b_spline:
      anchors = b_spline_anchors(knots, contour.closed);
      handles = third_handles(knots, contour.closed);
      break;
  }
  std::vector<Point> placed(count);
  for (std::size_t knot = 0; knot < count; ++knot) placed[knot] = lerp(knots[knot], anchors[knot], weights[knot]);
  replacements[contour.move] = std::vector{PathElement{PathVerb::move, {placed.front()}}};
  for (std::size_t index = 0; index < segments.size(); ++index) {
    const auto& source = segments[index];
    const std::size_t next = (index + 1) % count;
    const double start_weight = weights[index];
    const double end_weight = weights[next];
    const bool implicit = contour.implicit_close && index + 1 == segments.size();
    std::vector<PathElement> pieces;
    if (start_weight <= 0.0 && end_weight <= 0.0) {
      // Fully masked: the source element stays as authored.
      if (!implicit) pieces.push_back(path.elements[source.element]);
    } else if (mode == CurveInterpolation::step) {
      append_step(pieces, source, start_weight, end_weight);
    } else if (mode == CurveInterpolation::linear && start_weight >= 1.0 && end_weight >= 1.0) {
      pieces.push_back(line(placed[next]));
    } else {
      pieces.push_back(cubic(lerp(source.c1, handles[index].out, start_weight),
                             lerp(source.c2, handles[index].in, end_weight), placed[next]));
    }
    if (implicit) pieces.push_back(path.elements[contour.close]);
    replacements[source.element] = std::move(pieces);
  }
}

}  // namespace

CanonicalPath interpolate_curve(const CanonicalPath& path, const core::CurveInterpolationIntent& settings,
                                const CurveInterpolationFields& fields) {
  if (settings.mode == CurveInterpolation::keep) return path;
  const auto contours = contours_of(path);
  if (contours.empty()) return path;
  Replacements replacements(path.elements.size());
  for (const auto& contour : contours) rebuild_contour(path, contour, settings, fields, replacements);
  CanonicalPath output;
  output.fill_rule = path.fill_rule;
  // Element ranges follow each source element to its rebuilt elements.
  std::vector<std::size_t> first(path.elements.size() + 1);
  for (std::size_t index = 0; index < path.elements.size(); ++index) {
    first[index] = output.elements.size();
    if (replacements[index])
      output.elements.insert(output.elements.end(), replacements[index]->begin(), replacements[index]->end());
    else
      output.elements.push_back(path.elements[index]);
  }
  first.back() = output.elements.size();
  const auto mapped = [&](std::size_t index) { return first[std::min(index, path.elements.size())]; };
  output.selections = path.selections;
  for (auto& member : output.selections) {
    member.first = mapped(member.first);
    member.end = mapped(member.end);
  }
  output.point_anchors = path.point_anchors;
  for (auto& anchor : output.point_anchors) {
    anchor.first = mapped(anchor.first);
    anchor.end = mapped(anchor.end);
  }
  output.contour_sources = path.contour_sources;
  for (auto& source : output.contour_sources) {
    source.first = mapped(source.first);
    source.end = mapped(source.end);
  }
  // Exact cubic parameterizations describe the source handles, which no longer apply.
  point_math::update_bounds(output);
  return output;
}

std::size_t interpolated_element_bound(const CanonicalPath& path, CurveInterpolation mode) noexcept {
  if (mode == CurveInterpolation::keep) return path.elements.size();
  const auto closes = static_cast<std::size_t>(std::ranges::count(path.elements, PathVerb::close, &PathElement::verb));
  const std::size_t edges = path.elements.size() + closes;
  return mode == CurveInterpolation::step ? 2 * edges : edges;
}

}  // namespace vecto::geometry
