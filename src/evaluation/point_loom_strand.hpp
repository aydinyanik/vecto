#pragma once

#include "vecto/core/blend_spline.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/point_loom.hpp"
#include "vecto/geometry/path_gradient.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

namespace vecto::core {

// One Point Loom strand through its knots (two or more): straight segments for
// Linear, otherwise cubic segments whose tangents come from the shared Blend
// spline (Cubic, Akima or Monotone) per axis with unit knot spacing. Monotone
// never overshoots a knot on either axis. Two-knot strands stay straight and open.
// `closed` with three or more knots adds a segment from the last knot back to the
// first (using periodic tangents) followed by a close verb.
// `distances` receives each knot's arc distance from the first knot; a closed
// strand appends the full loop length as one extra entry.
inline CanonicalPath loom_strand_path(std::span<const Point> knots, LoomSpline spline, bool closed,
                                      EvaluationQuality quality, std::vector<double>& distances) {
  CanonicalPath path;
  path.elements.push_back({PathVerb::move, {{knots.front(), {}, {}}}});
  const bool loop = closed && knots.size() > 2;
  const std::size_t segments = loop ? knots.size() : knots.size() - 1;
  const auto knot = [&](std::size_t index) { return knots[index % knots.size()]; };
  distances.assign(segments + 1, 0.0);
  const bool curved = spline != LoomSpline::linear && knots.size() > 2;
  std::vector<double> x_tangents;
  std::vector<double> y_tangents;
  if (curved) {
    std::vector<double> x_slopes;
    std::vector<double> y_slopes;
    x_slopes.reserve(segments);
    y_slopes.reserve(segments);
    for (std::size_t i = 1; i <= segments; ++i) {
      x_slopes.push_back(knot(i).x - knot(i - 1).x);
      y_slopes.push_back(knot(i).y - knot(i - 1).y);
    }
    x_tangents = loop ? blend_spline_closed_tangents(x_slopes, spline) : blend_spline_tangents(x_slopes, spline);
    y_tangents = loop ? blend_spline_closed_tangents(y_slopes, spline) : blend_spline_tangents(y_slopes, spline);
  }
  const auto tangent = [&](const std::vector<double>& tangents, std::size_t index) {
    return tangents[index % tangents.size()];
  };
  for (std::size_t i = 1; i <= segments; ++i) {
    const auto a = knot(i - 1), b = knot(i);
    distances[i] = distances[i - 1] + std::hypot(b.x - a.x, b.y - a.y);
    if (curved) {
      // Hermite tangents per segment become Bézier handles at one third.
      const Point start_handle{a.x + tangent(x_tangents, i - 1) / 3.0, a.y + tangent(y_tangents, i - 1) / 3.0};
      const Point end_handle{b.x - tangent(x_tangents, i) / 3.0, b.y - tangent(y_tangents, i) / 3.0};
      path.elements.push_back({PathVerb::cubic, {{start_handle, end_handle, b}}});
    } else {
      path.elements.push_back({PathVerb::line, {{b, {}, {}}}});
    }
  }
  // The explicit closing segment ends on the first knot, so close adds no length.
  if (loop) path.elements.push_back({PathVerb::close, {}});
  if (curved) {
    const auto lengths = geometry::build_arc_length_table(path, quality);
    if (!lengths.contours.empty() && lengths.contours.front().segments.size() == segments)
      for (std::size_t i = 1; i <= segments; ++i)
        distances[i] = distances[i - 1] + lengths.contours.front().segments[i - 1].length;
  }
  // Control hull bounds conservatively include smooth overshoot.
  double left = knots.front().x, right = left;
  double top = knots.front().y, bottom = top;
  for (const auto& element : path.elements)
    for (std::size_t p = 0; element.verb != PathVerb::close &&
         p < (element.verb == PathVerb::cubic ? 3U : 1U); ++p) {
      left = std::min(left, element.points[p].x); right = std::max(right, element.points[p].x);
      top = std::min(top, element.points[p].y); bottom = std::max(bottom, element.points[p].y);
    }
  path.bounds = {left, top, right - left, bottom - top};
  return path;
}

}  // namespace vecto::core
