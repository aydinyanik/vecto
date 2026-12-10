#include "generate_bezier_handles.hpp"

#include "vecto/geometry/marker_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::PathElement;
using core::PathVerb;
using core::Point;

// A handle closer than this to its anchor is a sharp side.
constexpr double kCoincident = 1e-9;

struct Anchor final {
  Point point;
  std::size_t element{};  // the element whose anchor this is (Input and Field identity)
  std::optional<Point> in, out;
};

Point end_point(const PathElement& element) {
  switch (element.verb) {
    case PathVerb::quadratic: return element.points[1];
    case PathVerb::cubic: return element.points[2];
    case PathVerb::move:
    case PathVerb::line:
    case PathVerb::close: break;
  }
  return element.points[0];
}

double distance(Point a, Point b) {
  return std::hypot(a.x - b.x, a.y - b.y);
}

Point lerp(Point from, Point to, double amount) {
  return {from.x + (to.x - from.x) * amount, from.y + (to.y - from.y) * amount};
}

// The anchors of contour [first, end) with their incoming and outgoing handles.
// A closed contour whose last segment returns to its start names that anchor once.
void append_contour_anchors(const CanonicalPath& path, std::size_t first, std::size_t end,
                            std::vector<Anchor>& anchors) {
  const auto& elements = path.elements;
  const auto start = anchors.size();
  anchors.push_back({end_point(elements[first]), first, {}, {}});
  bool closed = false;
  for (auto index = first + 1; index < end; ++index) {
    const auto& element = elements[index];
    if (element.verb == PathVerb::close) {
      closed = true;
      continue;
    }
    if (element.verb == PathVerb::move) break;
    const Point previous = anchors.back().point;
    const Point point = end_point(element);
    std::optional<Point> incoming;
    if (element.verb == PathVerb::cubic) {
      anchors.back().out = element.points[0];
      incoming = element.points[1];
    } else if (element.verb == PathVerb::quadratic) {
      // Degree elevation: the cubic controls lie 2/3 of the way to the quadratic control.
      anchors.back().out = lerp(previous, element.points[0], 2.0 / 3.0);
      incoming = lerp(point, element.points[0], 2.0 / 3.0);
    }
    anchors.push_back({point, index, incoming, {}});
  }
  if (closed && anchors.size() - start > 1 && distance(anchors.back().point, anchors[start].point) <= kCoincident) {
    anchors[start].in = anchors.back().in;
    anchors.pop_back();
  }
}

std::size_t drawn_segments(const CanonicalPath& path) {
  return static_cast<std::size_t>(std::ranges::count_if(path.elements, [](const PathElement& element) {
    return element.verb != PathVerb::move && element.verb != PathVerb::close;
  }));
}

std::size_t control_points(PathVerb verb) {
  switch (verb) {
    case PathVerb::move:
    case PathVerb::line: return 1;
    case PathVerb::quadratic: return 2;
    case PathVerb::cubic: return 3;
    case PathVerb::close: break;
  }
  return 0;
}

// The angle that turns a marker's top (unit -y) to point from `from` toward `to`.
double heading(Point from, Point to) {
  return std::atan2(to.y - from.y, to.x - from.x) + std::numbers::pi / 2.0;
}

// The path direction at contour anchor `index`: its outgoing tangent, else its incoming
// tangent, else the straight segment to or from a neighboring anchor.
std::optional<double> path_heading(const std::vector<Anchor>& contour, std::size_t index) {
  const auto& anchor = contour[index];
  if (anchor.out && distance(*anchor.out, anchor.point) > kCoincident) return heading(anchor.point, *anchor.out);
  if (anchor.in && distance(*anchor.in, anchor.point) > kCoincident) return heading(*anchor.in, anchor.point);
  if (index + 1 < contour.size() && distance(contour[index + 1].point, anchor.point) > kCoincident)
    return heading(anchor.point, contour[index + 1].point);
  if (index > 0 && distance(contour[index - 1].point, anchor.point) > kCoincident)
    return heading(contour[index - 1].point, anchor.point);
  return std::nullopt;
}

class PartBuilder final {
 public:
  void marker(core::MarkerShape shape, Point center, double size, double radians) {
    if (!(size > 0.0)) return;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    const auto& unit = *shared_unit_marker_path(shape);
    const double scale = size / unit_marker_extent(shape);
    for (auto element : unit.elements) {
      for (std::size_t index = 0; index < control_points(element.verb); ++index) {
        const Point local = element.points[index];
        element.points[index] = {center.x + (local.x * cosine - local.y * sine) * scale,
                                 center.y + (local.x * sine + local.y * cosine) * scale};
        include(element.points[index]);
      }
      path_.elements.push_back(element);
    }
    segments_ += drawn_segments(unit);
  }

  void line(Point from, Point to) {
    if (distance(from, to) <= kCoincident) return;
    path_.elements.push_back({PathVerb::move, {from, {}, {}}});
    path_.elements.push_back({PathVerb::line, {to, {}, {}}});
    include(from);
    include(to);
    ++segments_;
  }

  [[nodiscard]] std::size_t segments() const noexcept { return segments_; }

  void finish(GenerateResult& result, GenerateRole role) {
    if (path_.elements.empty()) return;
    path_.bounds = {low_.x, low_.y, high_.x - low_.x, high_.y - low_.y};
    result.paths.emplace_back(std::move(path_), role);
  }

 private:
  void include(Point point) {
    low_ = {std::min(low_.x, point.x), std::min(low_.y, point.y)};
    high_ = {std::max(high_.x, point.x), std::max(high_.y, point.y)};
  }

  CanonicalPath path_;
  Point low_{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
  Point high_{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
  std::size_t segments_{};
};

}  // namespace

GenerateResult evaluate_bezier_handles(const std::vector<CanonicalPath>& input,
    const core::BezierHandlesIntent& intent, std::size_t max_segments, const GenerateEvaluationContext& context) {
  GenerateResult result;
  PartBuilder anchors, handles, lines;
  const double rotation = intent.rotation * std::numbers::pi / 180.0;
  const double flip = intent.flip_direction ? std::numbers::pi : 0.0;
  // Aligned markers add the authored rotation to the path or handle direction.
  const auto aligned = [&](std::optional<double> direction) {
    return intent.align_to_path && direction ? *direction + flip + rotation : rotation;
  };
  std::vector<Anchor> contour;
  for (std::size_t source = 0; source < input.size(); ++source) {
    const auto& path = input[source];
    const auto member = static_cast<std::uint32_t>(source);
    for (std::size_t first = 0; first < path.elements.size();) {
      std::size_t end = first + 1;
      while (end < path.elements.size() && path.elements[end].verb != PathVerb::move) ++end;
      if (path.elements[first].verb != PathVerb::move) {
        first = end;
        continue;
      }
      contour.clear();
      append_contour_anchors(path, first, end, contour);
      first = end;
      for (std::size_t index = 0; index < contour.size(); ++index) {
        const auto& anchor = contour[index];
        if (context.input_held && context.input_held(path, anchor.element)) continue;
        // Fields scale the sizes and the drawn handle length per anchor.
        const auto sampled = [&](std::string_view property, double base, double high) {
          return std::clamp(context.value(property, base, anchor.point, member, path, anchor.element), 0.0, high);
        };
        const double tangent = sampled(core::kBezierHandlesTangentLength, intent.tangent_length,
                                       core::kBezierHandlesMaximumLength) / 100.0;
        for (const auto& handle : {anchor.in, anchor.out}) {
          if (!handle || distance(*handle, anchor.point) <= kCoincident) continue;
          const Point drawn = lerp(anchor.point, *handle, tangent);
          lines.line(anchor.point, drawn);
          handles.marker(intent.handle_shape, drawn,
                         sampled(core::kBezierHandlesHandleSize, intent.handle_size, core::kBezierHandlesMaximumSize),
                         aligned(heading(anchor.point, *handle)));
        }
        anchors.marker(intent.anchor_shape, anchor.point,
                       sampled(core::kBezierHandlesAnchorSize, intent.anchor_size, core::kBezierHandlesMaximumSize),
                       aligned(path_heading(contour, index)));
        if (anchors.segments() + handles.segments() + lines.segments() > max_segments) {
          result.overflow = true;
          return result;
        }
      }
    }
  }
  lines.finish(result, GenerateRole::tertiary);
  handles.finish(result, GenerateRole::secondary);
  anchors.finish(result, GenerateRole::primary);
  result.valid_empty = result.paths.empty();
  return result;
}

}  // namespace vecto::geometry
