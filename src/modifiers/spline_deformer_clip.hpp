#pragma once

#include "spline_deformer_map.hpp"
#include "../geometry/point_math.hpp"

namespace vecto::core::spline_clip {

using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::lerp;
using geometry::point_math::cubic_point;
using geometry::point_math::cubic_derivative;

// Split open curves at the strip boundaries without flattening their source.
inline std::vector<double> boundary_parameters(const std::array<Point, 4>& curve,
                                               double left, double right) {
  std::vector<double> monotone{0.0, 1.0}, cuts{0.0, 1.0};
  const double a = 3 * (-curve[0].x + 3 * curve[1].x - 3 * curve[2].x + curve[3].x);
  const double b = 6 * (curve[0].x - 2 * curve[1].x + curve[2].x);
  const double c = 3 * (curve[1].x - curve[0].x);
  const auto extremum = [&](double t) { if (t > 0 && t < 1) monotone.push_back(t); };
  if (std::abs(a) < 1e-12) {
    if (std::abs(b) > 1e-12) extremum(-c / b);
  } else if (const double discriminant = b * b - 4 * a * c; discriminant >= 0) {
    const double root = std::sqrt(discriminant);
    extremum((-b - root) / (2 * a)); extremum((-b + root) / (2 * a));
  }
  std::sort(monotone.begin(), monotone.end());
  const auto x = [&](double t) { return cubic_point(curve[0], curve[1], curve[2], curve[3], t).x; };
  for (const double boundary : {left, right}) for (std::size_t i = 1; i < monotone.size(); ++i) {
    double lo = monotone[i - 1], hi = monotone[i];
    const double first = x(lo) - boundary, last = x(hi) - boundary;
    if (first == 0) cuts.push_back(lo);
    if (last == 0) cuts.push_back(hi);
    if ((first < 0) == (last < 0) || first == 0 || last == 0) continue;
    for (unsigned step = 0; step < 56; ++step) {
      const double mid = (lo + hi) * .5;
      if ((x(mid) < boundary) == (first < 0)) lo = mid; else hi = mid;
    }
    cuts.push_back((lo + hi) * .5);
  }
  std::sort(cuts.begin(), cuts.end());
  cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double a, double b) {
    return std::abs(a - b) < 1e-14;
  }), cuts.end());
  return cuts;
}

inline void clip_open_contour(const CanonicalPath& source, std::size_t first, std::size_t end,
                              double left, double right, CanonicalPath& output) {
  Point current = source.elements[first].points[0];
  bool connected = false;
  const auto inherit_point = [&](std::size_t source_element, std::size_t output_element) {
    for (const auto& member : source.selections) {
      if (selection_marks_points(member.selection.key) &&
          source_element >= member.first && source_element < member.end) {
        output.selections.push_back({member.selection, output_element, output_element + 1});
      }
    }
    for (const auto& member : source.point_anchors) {
      if (source_element >= member.first && source_element < member.end) {
        output.point_anchors.push_back({member.anchor, output_element, output_element + 1});
      }
    }
  };
  if (end == first + 1 && current.x >= left && current.x <= right) {
    const auto begin = output.elements.size();
    output.elements.push_back(source.elements[first]);
    inherit_selection(source, first, output, begin, false);
    inherit_point(first, begin);
  }
  for (std::size_t i = first + 1; i < end; ++i) {
    const auto& element = source.elements[i];
    std::array<Point, 4> curve;
    if (element.verb == PathVerb::cubic) curve = {current, element.points[0], element.points[1], element.points[2]};
    else if (element.verb == PathVerb::quadratic)
      curve = {current, lerp(current, element.points[0], 2.0 / 3.0),
          lerp(element.points[1], element.points[0], 2.0 / 3.0), element.points[1]};
    else curve = {current, lerp(current, element.points[0], 1.0 / 3.0),
        lerp(current, element.points[0], 2.0 / 3.0), element.points[0]};
    const auto cuts = boundary_parameters(curve, left, right);
    for (std::size_t j = 1; j < cuts.size(); ++j) {
      const double t0 = cuts[j - 1], t1 = cuts[j];
      const auto middle = cubic_point(curve[0], curve[1], curve[2], curve[3], (t0 + t1) * .5);
      if (middle.x < left || middle.x > right) { connected = false; continue; }
      const auto p0 = cubic_point(curve[0], curve[1], curve[2], curve[3], t0);
      const auto p3 = cubic_point(curve[0], curve[1], curve[2], curve[3], t1);
      const auto begin = output.elements.size();
      if (!connected) {
        const auto move = output.elements.size();
        output.elements.push_back({PathVerb::move, {p0, {}, {}}});
        if (j == 1) inherit_point(i - 1, move);
      }
      if (element.verb == PathVerb::line) output.elements.push_back({PathVerb::line, {p3, {}, {}}});
      else {
        const auto p1 = add(p0, mul(cubic_derivative(curve[0], curve[1], curve[2], curve[3], t0), (t1 - t0) / 3));
        const auto p2 = sub(p3, mul(cubic_derivative(curve[0], curve[1], curve[2], curve[3], t1), (t1 - t0) / 3));
        output.elements.push_back({PathVerb::cubic, {p1, p2, p3}});
      }
      inherit_selection(source, i, output, begin, false);
      if (j + 1 == cuts.size()) inherit_point(i, output.elements.size() - 1);
      connected = true;
    }
    current = curve[3];
  }
}

inline BooleanPathOperationResult clip_to_spline(const std::shared_ptr<const CanonicalPath>& source,
    const BendIntent& intent, Rect scope, const SplineDeformerPlan& plan, double tolerance) {
  BooleanPathOperationResult result; result.path = source;
  if (intent.spline_boundary != SplineBoundaryMode::clamp || plan.spline.contours.empty() ||
      plan.spline.contours.front().length <= 1e-12) return result;
  auto output = std::make_shared<CanonicalPath>(); output->fill_rule = source->fill_rule;
  double left = source->bounds.x, right = left + source->bounds.width;
  const auto restrict_to = [&](const geometry::ArcLengthTable& reference) {
    const double start = spline_parameter(0, intent, scope, reference);
    const double end = spline_parameter(1, intent, scope, reference);
    if (std::min(start, end) >= 0 && std::max(start, end) <= 1) return true;
    if (std::max(start, end) < 0 || std::min(start, end) > 1) return false;
    const double x0 = scope.x - scope.width * start / (end - start);
    const double x1 = scope.x + scope.width * (1 - start) / (end - start);
    left = std::max(left, std::min(x0, x1)); right = std::min(right, std::max(x0, x1));
    return right >= left;
  };
  if (!restrict_to(plan.spline) || (intent.spline_stretch_to_rail && scope.height > 1e-12 &&
      !plan.rail.contours.empty() && plan.rail.contours.front().length > 1e-12 && !restrict_to(plan.rail))) {
    result.path = output; return result;
  }
  if (left == source->bounds.x && right == source->bounds.x + source->bounds.width) return result;
  auto closed = std::make_shared<CanonicalPath>(); closed->fill_rule = source->fill_rule;
  for (std::size_t first = 0; first < source->elements.size();) {
    std::size_t end = first + 1;
    while (end < source->elements.size() && source->elements[end].verb != PathVerb::move) ++end;
    if (source->elements[end - 1].verb == PathVerb::close) {
      for (std::size_t i = first; i < end; ++i) {
        const auto begin = closed->elements.size(); closed->elements.push_back(source->elements[i]);
        inherit_selection(*source, i, *closed, begin);
      }
    } else clip_open_contour(*source, first, end, left, right, *output);
    first = end;
  }
  if (!closed->elements.empty()) {
    geometry::point_math::update_bounds(*closed);
    const double pad = std::max(1.0, closed->bounds.height * .01);
    const double top = closed->bounds.y - pad, bottom = closed->bounds.y + closed->bounds.height + pad;
    auto strip = std::make_shared<CanonicalPath>();
    strip->elements = {{PathVerb::move, {{{left, top}, {}, {}}}},
        {PathVerb::line, {{{right, top}, {}, {}}}}, {PathVerb::line, {{{right, bottom}, {}, {}}}},
        {PathVerb::line, {{{left, bottom}, {}, {}}}}, {PathVerb::close, {}}};
    geometry::point_math::update_bounds(*strip);
    // Reuse the geometry adapter for closed fills: holes and disconnected pieces
    // need genuine intersection, rather than artificial bridges on the boundary.
    const auto clipped = evaluate_boolean_paths({closed, strip}, BooleanMode::intersection,
        {EvaluationQuality::final, tolerance, closed->fill_rule});
    if (!clipped.path || clipped.warning) { result.warning = clipped.warning.value_or("Spline clamp failed"); return result; }
    const auto begin = output->elements.size();
    output->elements.insert(output->elements.end(), clipped.path->elements.begin(), clipped.path->elements.end());
    output->fill_rule = clipped.path->fill_rule;
    for (const auto& member : closed->selections)
      if (member.first == 0 && member.end == closed->elements.size())
        output->selections.push_back({member.selection, begin, output->elements.size()});
    if (closed->contour_sources.size() == 1)
      output->contour_sources.push_back({closed->contour_sources.front().contour, begin, output->elements.size()});
  }
  geometry::point_math::update_bounds(*output);
  result.path = std::move(output); return result;
}

} // namespace vecto::core::spline_clip
