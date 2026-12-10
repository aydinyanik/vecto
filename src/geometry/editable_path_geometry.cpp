#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/point_population.hpp"
#include "point_selection_geometry.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace vecto::core {
namespace {

using geometry::point_math::add;
using geometry::point_math::dot;
using geometry::point_math::mul;
using geometry::point_math::sub;
using geometry::point_math::cubic_point;
using geometry::point_math::cubic_derivative;
using geometry::point_math::cubic_second_derivative;

bool near(Point left, Point right) noexcept {
  return std::abs(left.x - right.x) <= 1.0e-10 &&
      std::abs(left.y - right.y) <= 1.0e-10;
}

using geometry::point_math::include_point;

double squared_distance(Point first, Point second) noexcept {
  const Point difference = sub(first, second);
  return dot(difference, difference);
}

void include_extrema(double p0, double p1, double p2, double p3,
                     Point c0, Point c1, Point c2, Point c3,
                     Rect& bounds, bool& first) noexcept {
  const double a = -p0 + 3.0 * p1 - 3.0 * p2 + p3;
  const double b = 2.0 * (p0 - 2.0 * p1 + p2);
  const double c = p1 - p0;
  constexpr double epsilon = 1.0e-14;
  if (std::abs(a) <= epsilon) {
    if (std::abs(b) > epsilon) {
      const double t = -c / b;
      if (t > 0.0 && t < 1.0) include_point(bounds, first, cubic_point(c0, c1, c2, c3, t));
    }
    return;
  }
  const double discriminant = b * b - 4.0 * a * c;
  if (discriminant < 0.0) return;
  const double root = std::sqrt(discriminant);
  for (const double t : {(-b - root) / (2.0 * a), (-b + root) / (2.0 * a)}) {
    if (t > 0.0 && t < 1.0) include_point(bounds, first, cubic_point(c0, c1, c2, c3, t));
  }
}

PathPointType inferred_type(const PathAnchorIntent& anchor) noexcept {
  if (!anchor.incoming && !anchor.outgoing) return PathPointType::sharp;
  if (!anchor.incoming || !anchor.outgoing) return PathPointType::corner;
  const double cross = anchor.incoming->x * anchor.outgoing->y -
      anchor.incoming->y * anchor.outgoing->x;
  const double dot = anchor.incoming->x * anchor.outgoing->x +
      anchor.incoming->y * anchor.outgoing->y;
  if (std::abs(cross) > 1.0e-8 || dot >= 0.0) return PathPointType::corner;
  const double incoming = std::hypot(anchor.incoming->x, anchor.incoming->y);
  const double outgoing = std::hypot(anchor.outgoing->x, anchor.outgoing->y);
  return std::abs(incoming - outgoing) <= 1.0e-8
      ? PathPointType::symmetric : PathPointType::smooth;
}

void finish_contour(PathContourIntent& contour, bool closed) {
  if (contour.anchors.empty()) return;
  contour.closed = closed && contour.anchors.size() >= 2;
  if (contour.closed && contour.anchors.size() >= 2 &&
      near(contour.anchors.front().position, contour.anchors.back().position)) {
    auto duplicate = std::move(contour.anchors.back());
    contour.anchors.pop_back();
    if (duplicate.incoming) contour.anchors.front().incoming = duplicate.incoming;
  } else if (contour.closed) {
    contour.segments.push_back(make_uuid_v7());
  }
  const std::size_t expected = contour.closed ? contour.anchors.size() :
      (contour.anchors.empty() ? 0 : contour.anchors.size() - 1);
  contour.segments.resize(expected);
  for (auto& segment : contour.segments) if (segment.text().empty()) segment = make_uuid_v7();
  for (auto& anchor : contour.anchors) anchor.type = inferred_type(anchor);
}

}  // namespace

std::optional<PathSegmentLocation> nearest_path_segment(
    const PathIntent& path, Point local_query) noexcept {
  if (!is_finite(local_query.x) || !is_finite(local_query.y)) return std::nullopt;
  std::optional<PathSegmentLocation> result;
  for (const auto& contour : path.contours) {
    for (std::size_t index = 0; index < contour.segments.size(); ++index) {
      const auto& start = contour.anchors[index];
      const auto& end = contour.anchors[(index + 1) % contour.anchors.size()];
      const Point p0 = start.position;
      const Point p1 = start.outgoing ? add(p0, *start.outgoing) : p0;
      const Point p3 = end.position;
      const Point p2 = end.incoming ? add(p3, *end.incoming) : p3;
      const bool is_cubic = start.outgoing.has_value() || end.incoming.has_value();
      double parameter{};
      if (!is_cubic) {
        const Point direction = sub(p3, p0);
        const double denominator = dot(direction, direction);
        parameter = denominator <= 1.0e-20 ? 0.0 : std::clamp(
            dot(sub(local_query, p0), direction) / denominator, 0.0, 1.0);
      } else {
        double best = std::numeric_limits<double>::infinity();
        for (int sample = 0; sample <= 32; ++sample) {
          const double candidate_parameter = static_cast<double>(sample) / 32.0;
          const double candidate_distance = squared_distance(
              local_query, cubic_point(p0, p1, p2, p3, candidate_parameter));
          if (candidate_distance < best) {
            best = candidate_distance;
            parameter = candidate_parameter;
          }
        }
        for (int iteration = 0; iteration < 8; ++iteration) {
          const Point point = cubic_point(p0, p1, p2, p3, parameter);
          const Point first = cubic_derivative(p0, p1, p2, p3, parameter);
          const Point second = cubic_second_derivative(p0, p1, p2, p3, parameter);
          const Point offset = sub(point, local_query);
          const double denominator = dot(first, first) + dot(offset, second);
          if (std::abs(denominator) <= 1.0e-16) break;
          parameter = std::clamp(parameter - dot(offset, first) / denominator, 0.0, 1.0);
        }
      }
      const Point point = is_cubic ? cubic_point(p0, p1, p2, p3, parameter)
                                   : add(p0, mul(sub(p3, p0), parameter));
      const double candidate_distance = squared_distance(local_query, point);
      if (!result || candidate_distance < result->squared_distance ||
          (candidate_distance == result->squared_distance &&
           contour.segments[index].text() < result->segment.text())) {
        result = PathSegmentLocation{contour.id, contour.segments[index], parameter,
                                     point, candidate_distance};
      }
    }
  }
  return result;
}

CanonicalPath make_editable_path(const PathIntent& value) {
  if (std::ranges::any_of(value.contours, [](const PathContourIntent& contour) {
        return std::ranges::any_of(contour.anchors, [](const PathAnchorIntent& anchor) {
          return anchor.corner_radius && *anchor.corner_radius > 0.0;
        });
      }))
    return evaluate_live_path_corners(value);
  CanonicalPath result;
  result.fill_rule = value.even_odd ? FillRule::even_odd : FillRule::non_zero;
  Rect bounds{};
  bool first_bound = true;
  for (const auto& contour : value.contours) {
    if (contour.anchors.empty()) continue;
    const auto first_element = result.elements.size();
    const auto& first = contour.anchors.front();
    result.elements.push_back({PathVerb::move, {{first.position, {}, {}}}});
    select_authored_anchor(result, value, first.id, result.elements.size() - 1);
    include_point(bounds, first_bound, first.position);
    const std::size_t segment_count = contour.closed ? contour.anchors.size() :
        contour.anchors.size() - 1;
    for (std::size_t index = 0; index < segment_count; ++index) {
      const auto& start = contour.anchors[index];
      const auto& end = contour.anchors[(index + 1) % contour.anchors.size()];
      if (!start.outgoing && !end.incoming) {
        result.elements.push_back({PathVerb::line, {{end.position, {}, {}}}});
        select_authored_anchor(result, value, end.id, result.elements.size() - 1);
        include_point(bounds, first_bound, end.position);
        continue;
      }
      const Point c1 = start.outgoing ? add(start.position, *start.outgoing) : start.position;
      const Point c2 = end.incoming ? add(end.position, *end.incoming) : end.position;
      result.elements.push_back({PathVerb::cubic, {{c1, c2, end.position}}});
      select_authored_anchor(result, value, end.id, result.elements.size() - 1);
      include_point(bounds, first_bound, end.position);
      include_extrema(start.position.x, c1.x, c2.x, end.position.x,
                      start.position, c1, c2, end.position, bounds, first_bound);
      include_extrema(start.position.y, c1.y, c2.y, end.position.y,
                      start.position, c1, c2, end.position, bounds, first_bound);
    }
    if (contour.closed) {
      result.elements.push_back({PathVerb::close, {}});
      select_authored_anchor(result, value, first.id, result.elements.size() - 1);
    }
    result.contour_sources.push_back({contour.id, first_element, result.elements.size()});
  }
  if (!first_bound) result.bounds = bounds;
  return result;
}

PathIntent editable_path_from_canonical(
    const CanonicalPath& source, Uuid owner, std::string name,
    TransformIntent transform, std::optional<Uuid> parent,
    std::vector<Uuid> children) {
  PathIntent result;
  result.id = std::move(owner);
  result.name = std::move(name);
  result.transform = std::move(transform);
  result.parent = std::move(parent);
  result.children = std::move(children);
  result.even_odd = source.fill_rule == FillRule::even_odd;

  PathContourIntent contour;
  auto begin = [&](Point point) {
    if (!contour.anchors.empty()) {
      finish_contour(contour, false);
      result.contours.push_back(std::move(contour));
      contour = {};
    }
    contour.id = make_uuid_v7();
    contour.anchors.push_back({make_uuid_v7(), point});
  };
  for (const auto& element : source.elements) {
    switch (element.verb) {
      case PathVerb::move:
        begin(element.points[0]);
        break;
      case PathVerb::line:
        if (contour.anchors.empty()) begin(element.points[0]);
        else {
          contour.segments.push_back(make_uuid_v7());
          contour.anchors.push_back({make_uuid_v7(), element.points[0]});
        }
        break;
      case PathVerb::quadratic:
        if (!contour.anchors.empty()) {
          auto& previous = contour.anchors.back();
          const Point end = element.points[1];
          previous.outgoing = mul(sub(element.points[0], previous.position), 2.0 / 3.0);
          PathAnchorIntent anchor{make_uuid_v7(), end};
          anchor.incoming = mul(sub(element.points[0], end), 2.0 / 3.0);
          contour.segments.push_back(make_uuid_v7());
          contour.anchors.push_back(std::move(anchor));
        }
        break;
      case PathVerb::cubic:
        if (!contour.anchors.empty()) {
          auto& previous = contour.anchors.back();
          previous.outgoing = sub(element.points[0], previous.position);
          PathAnchorIntent anchor{make_uuid_v7(), element.points[2]};
          anchor.incoming = sub(element.points[1], element.points[2]);
          contour.segments.push_back(make_uuid_v7());
          contour.anchors.push_back(std::move(anchor));
        }
        break;
      case PathVerb::close:
        if (!contour.anchors.empty()) {
          finish_contour(contour, true);
          result.contours.push_back(std::move(contour));
          contour = {};
        }
        break;
    }
  }
  if (!contour.anchors.empty()) {
    finish_contour(contour, false);
    result.contours.push_back(std::move(contour));
  }
  return result;
}

}  // namespace vecto::core
