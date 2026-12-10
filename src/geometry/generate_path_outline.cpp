#include "generate_path_outline.hpp"
#include "curve_sites.hpp"
#include "variable_polyline_stroke.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::Point;

constexpr double kEpsilon = 1e-9;
using DistanceAt = OutlineDistanceAt;

core::StrokeJoin outline_stroke_join(core::GenerateLineJoin join) noexcept {
  return join == core::GenerateLineJoin::round ? core::StrokeJoin::round
      : join == core::GenerateLineJoin::bevel ? core::StrokeJoin::bevel
                                              : core::StrokeJoin::miter;
}

CanonicalPath boolean_pair(const CanonicalPath& left, const CanonicalPath& right,
                           core::BooleanMode mode) {
  const auto result = core::evaluate_boolean_paths(
      {std::make_shared<const CanonicalPath>(left),
       std::make_shared<const CanonicalPath>(right)}, mode);
  return result.path && !result.warning ? *result.path : CanonicalPath{};
}

Point element_end(const core::PathElement& element) noexcept {
  return element.points[element.verb == core::PathVerb::cubic ? 2 : element.verb == core::PathVerb::quadratic ? 1 : 0];
}

// The source's stroke band, with long closed contours stroked as overlapping open chunks.
// One stroke of a long wavy contour overlaps itself everywhere and the Boolean resolves
// all of it at once; local chunks merge in parallel, each pair with few crossings.
// Chunks overlap by two segments with butt caps, so every join is drawn by one chunk
// and no cap edge coincides with another piece's outline.
std::vector<std::shared_ptr<const CanonicalPath>> stroke_pieces(const CanonicalPath& source, double width,
                                                                core::StrokeJoin join, std::size_t chunk_size) {
  std::vector<std::shared_ptr<const CanonicalPath>> pieces;
  const auto add = [&](const CanonicalPath& path) {
    auto stroke = core::expand_canonical_stroke(path, width, core::StrokeCap::butt, join, 4.0);
    if (!stroke.elements.empty()) pieces.push_back(std::make_shared<const CanonicalPath>(std::move(stroke)));
  };
  CanonicalPath whole;
  std::vector<core::PathElement> segments;
  Point start{}, current{};
  const auto finish = [&](bool closed) {
    if (closed && !segments.empty() && current != start) segments.push_back({core::PathVerb::line, {start, {}, {}}});
    const auto count = segments.size();
    if (!closed || count <= 2 * chunk_size) {
      if (!segments.empty() || closed) whole.elements.push_back({core::PathVerb::move, {start, {}, {}}});
      whole.elements.insert(whole.elements.end(), segments.begin(), segments.end());
      if (closed) whole.elements.push_back({core::PathVerb::close, {}});
    } else {
      for (std::size_t first = 0; first < count; first += chunk_size) {
        CanonicalPath chunk;
        chunk.elements.push_back({core::PathVerb::move, {first ? element_end(segments[first - 1]) : start, {}, {}}});
        for (std::size_t index = 0; index < chunk_size + 2; ++index) chunk.elements.push_back(segments[(first + index) % count]);
        add(chunk);
      }
    }
    segments.clear();
  };
  for (const auto& element : source.elements) {
    if (element.verb == core::PathVerb::move) {
      if (!segments.empty()) finish(false);
      start = current = element.points[0];
    } else if (element.verb == core::PathVerb::close) {
      finish(true);
      current = start;
    } else {
      segments.push_back(element);
      current = element_end(element);
    }
  }
  if (!segments.empty()) finish(false);
  if (!whole.elements.empty()) add(whole);
  return pieces;
}

CanonicalPath occupied_offset(const CanonicalPath& source, double distance,
                              core::GenerateLineJoin join) {
  if (std::abs(distance) <= kEpsilon) return source;
  const auto mode = distance > 0.0 ? core::BooleanMode::union_ : core::BooleanMode::difference;
  // PathOps can fail on one merge of a heavily self-overlapping band; another chunk size
  // pairs different pieces. One stroke of a long contour can take tens of seconds to fail,
  // so it is tried only on short sources.
  bool chunked = false;
  for (const std::size_t chunk : {std::size_t{32}, std::size_t{41}}) {
    auto operands = stroke_pieces(source, 2.0 * std::abs(distance), outline_stroke_join(join), chunk);
    if (operands.empty()) return {};
    if (operands.size() == 1) break;
    chunked = true;
    operands.insert(operands.begin(), std::make_shared<const CanonicalPath>(source));
    // Difference subtracts the union of every piece from the source.
    const auto result = core::evaluate_boolean_paths(operands, mode);
    if (result.path && !result.warning) return *result.path;
  }
  if (chunked && source.elements.size() > 1000) return {};
  const CanonicalPath stroke = core::expand_canonical_stroke(
      source, 2.0 * std::abs(distance), core::StrokeCap::butt, outline_stroke_join(join), 4.0);
  return stroke.elements.empty() ? CanonicalPath{} : boolean_pair(source, stroke, mode);
}

// Flattening tolerance, also the width below which Field bands are removed.
double outline_tolerance(core::EvaluationQuality quality) noexcept {
  return quality == core::EvaluationQuality::final ? 0.1 :
      quality == core::EvaluationQuality::interactive ? 0.5 : 0.25;
}

// Closed contours flattened within `tolerance`, each vertex carrying the Field
// distance. Edges are split only where the distance departs from linear. With
// `identity` each sample also names its CurveSite on `path`.
using SampledContours = std::vector<std::vector<WidthVertex>>;
SampledContours sample_contours(const CanonicalPath& path, double tolerance,
                                const DistanceAt& distance_at, bool refine_edges = true, bool identity = false) {
  SampledContours contours;
  std::vector<Point> points;
  std::vector<bool> anchors;
  std::vector<std::size_t> elements;
  const auto finish = [&] {
    if (points.size() > 1 && point_math::length(point_math::sub(points.front(), points.back())) <= kEpsilon) {
      points.pop_back(); anchors.pop_back(); elements.pop_back();
    }
    if (points.size() >= 3) {
      auto& contour = contours.emplace_back();
      const auto sites = identity ? polyline_sites(points, anchors, elements, true) : std::vector<CurveSite>{};
      const auto at = [&](Point point, const CurveSite& site) { return distance_at(point, identity ? &site : nullptr); };
      const auto refine = [&](auto&& self, WidthVertex a, CurveSite site_a, WidthVertex b, CurveSite site_b,
                              int depth) -> void {
        if (!refine_edges || depth >= 8 || point_math::length(point_math::sub(b.point, a.point)) <= 4.0 * tolerance) return;
        const Point middle = point_math::lerp(a.point, b.point, 0.5);
        const auto site = identity ? edge_site(site_a, site_b, 0.5) : CurveSite{};
        const WidthVertex mid{middle, at(middle, site)};
        if (std::abs(mid.half_width - (a.half_width + b.half_width) * 0.5) <= tolerance) return;
        self(self, a, site_a, mid, site, depth + 1); contour.push_back(mid); self(self, mid, site, b, site_b, depth + 1);
      };
      const auto site_of = [&](std::size_t index) { return identity ? sites[index] : CurveSite{}; };
      std::vector<WidthVertex> vertices;
      for (std::size_t i = 0; i < points.size(); ++i) vertices.push_back({points[i], at(points[i], site_of(i))});
      for (std::size_t i = 0; i < vertices.size(); ++i) {
        const auto next = (i + 1) % vertices.size();
        contour.push_back(vertices[i]);
        refine(refine, vertices[i], site_of(i), vertices[next], site_of(next), 0);
      }
    }
    points.clear(); anchors.clear(); elements.clear();
  };
  const auto push = [&](Point point, bool anchor, std::size_t element) {
    points.push_back(point); anchors.push_back(anchor); elements.push_back(element);
  };
  const auto cubic = [&](Point p0, Point p1, Point p2, Point p3, std::size_t element) {
    const double deviation = std::max(
        point_math::length(point_math::add(point_math::sub(p0, point_math::mul(p1, 2.0)), p2)),
        point_math::length(point_math::add(point_math::sub(p1, point_math::mul(p2, 2.0)), p3)));
    const int steps = std::clamp(static_cast<int>(std::ceil(std::sqrt(0.75 * deviation / tolerance))), 1, 256);
    for (int step = 1; step <= steps; ++step)
      push(point_math::cubic_point(p0, p1, p2, p3, static_cast<double>(step) / steps), step == steps, element);
  };
  for (std::size_t index = 0; index < path.elements.size(); ++index) {
    const auto& element = path.elements[index];
    switch (element.verb) {
      case core::PathVerb::move: finish(); push(element.points[0], true, index); break;
      case core::PathVerb::line: if (!points.empty()) push(element.points[0], true, index); break;
      case core::PathVerb::quadratic:
        if (!points.empty()) {
          const Point start = points.back(), control = element.points[0], end = element.points[1];
          cubic(start, point_math::lerp(start, control, 2.0 / 3.0), point_math::lerp(end, control, 2.0 / 3.0), end, index);
        }
        break;
      case core::PathVerb::cubic:
        if (!points.empty()) cubic(points.back(), element.points[0], element.points[1], element.points[2], index);
        break;
      case core::PathVerb::close: finish(); break;
    }
  }
  finish();
  return contours;
}

// Nonzero band around every contour, half width from `width_of` each vertex.
template <typename WidthOf>
CanonicalPath variable_band(const SampledContours& contours, core::GenerateLineJoin join,
                            double tolerance, WidthOf width_of) {
  CanonicalPath path;
  path.fill_rule = core::FillRule::non_zero;
  std::vector<WidthVertex> widths;
  for (const auto& contour : contours) {
    widths.clear();
    for (const auto& vertex : contour) widths.push_back({vertex.point, width_of(vertex.half_width)});
    for (const auto& ring : variable_polyline_stroke(widths, outline_stroke_join(join), 4.0, tolerance)) {
      path.elements.push_back({core::PathVerb::move, {{ring.front(), {}, {}}}});
      for (std::size_t i = 1; i < ring.size(); ++i)
        path.elements.push_back({core::PathVerb::line, {{ring[i], {}, {}}}});
      path.elements.push_back({core::PathVerb::close, {}});
    }
  }
  point_math::update_bounds(path);
  return path;
}

// Occupied offset by a signed Field distance: grow by its positive part and
// shrink by its negative part, like the uniform stroke-and-boolean offset. The
// bands follow `identity` when set: Booleans do not keep source elements, so
// Fields reading element membership sample the source's own contours.
CanonicalPath occupied_offset_at(const CanonicalPath& source, core::GenerateLineJoin join,
                                 core::EvaluationQuality quality, const DistanceAt& distance_at, bool refine = true,
                                 const CanonicalPath* identity = nullptr) {
  const double tolerance = outline_tolerance(quality);
  const auto contours = sample_contours(identity ? *identity : source, tolerance, distance_at, refine, identity);
  CanonicalPath result = source;
  const auto grow = variable_band(contours, join, tolerance, [](double d) { return std::max(d, 0.0); });
  if (!grow.elements.empty()) result = boolean_pair(result, grow, core::BooleanMode::union_);
  const auto shrink = variable_band(contours, join, tolerance, [](double d) { return std::max(-d, 0.0); });
  if (!shrink.elements.empty() && !result.elements.empty())
    result = boolean_pair(result, shrink, core::BooleanMode::difference);
  return result;
}

// Drops line vertices within `tolerance` of the simplified run (Ramer-Douglas-Peucker).
// Deformers and resampling hand Path Offset polylines of thousands of nearly collinear
// segments; the Booleans' cost grows far faster than the vertex count.
CanonicalPath thin_line_runs(const CanonicalPath& path, double tolerance) {
  CanonicalPath result;
  result.fill_rule = path.fill_rule;
  result.bounds = path.bounds;
  result.elements.reserve(path.elements.size());
  std::vector<Point> run;  // the run's start point, then its line ends
  std::vector<char> keep;
  std::vector<std::pair<std::size_t, std::size_t>> spans;
  const auto line_to = [&](Point point) { result.elements.push_back({core::PathVerb::line, {point, {}, {}}}); };
  // `virtual_end`: the run closes at its start, which the close element draws.
  const auto flush = [&](bool virtual_end) {
    if (run.size() > 2) {
      keep.assign(run.size(), 0);
      keep.front() = keep.back() = 1;
      spans.assign(1, {0, run.size() - 1});
      while (!spans.empty()) {
        const auto [first, last] = spans.back();
        spans.pop_back();
        const Point a = run[first], d = point_math::sub(run[last], a);
        const double length = point_math::length(d);
        double farthest = -1.0;
        std::size_t at = first;
        for (std::size_t index = first + 1; index < last; ++index) {
          const Point v = point_math::sub(run[index], a);
          const double distance = length > kEpsilon ? std::abs(v.x * d.y - v.y * d.x) / length : point_math::length(v);
          if (distance > farthest) { farthest = distance; at = index; }
        }
        if (farthest > tolerance) { keep[at] = 1; spans.push_back({first, at}); spans.push_back({at, last}); }
      }
      for (std::size_t index = 1; index + (virtual_end ? 1 : 0) < run.size(); ++index)
        if (keep[index]) line_to(run[index]);
    } else {
      for (std::size_t index = 1; index + (virtual_end ? 1 : 0) < run.size(); ++index) line_to(run[index]);
    }
    run.clear();
  };
  Point current{}, start{};
  for (const auto& element : path.elements) {
    switch (element.verb) {
    case core::PathVerb::move:
      flush(false);
      result.elements.push_back(element);
      current = start = element.points[0];
      run = {current};
      break;
    case core::PathVerb::line:
      if (run.empty()) run = {current};
      run.push_back(current = element.points[0]);
      break;
    case core::PathVerb::quadratic:
    case core::PathVerb::cubic:
      flush(false);
      result.elements.push_back(element);
      current = element.points[element.verb == core::PathVerb::cubic ? 2 : 1];
      run = {current};
      break;
    case core::PathVerb::close:
      if (run.size() > 1) { run.push_back(start); flush(true); } else run.clear();
      result.elements.push_back(element);
      current = start;
      break;
    }
  }
  flush(false);
  return result;
}

}  // namespace

std::optional<CanonicalPath> offset_filled_region(const CanonicalPath& source, core::GenerateLineJoin join,
    double distance, core::EvaluationQuality quality, const DistanceAt& distance_at, bool refine, bool by_source) {
  const CanonicalPath thinned = thin_line_runs(source, outline_tolerance(quality) * 0.25);
  const CanonicalPath occupied = boolean_pair(thinned, thinned, core::BooleanMode::union_);
  if (occupied.elements.empty()) return std::nullopt;
  auto region = distance_at ? occupied_offset_at(occupied, join, quality, distance_at, refine, by_source ? &source : nullptr)
                            : occupied_offset(occupied, distance, join);
  if (region.elements.empty()) return std::nullopt;
  return region;
}

std::optional<CanonicalPath> evaluate_path_outline(const CanonicalPath& source,
    const core::GenerateModifierIntent& intent, const GenerateEvaluationContext& context) {
  const CanonicalPath thinned = thin_line_runs(source, outline_tolerance(context.quality) * 0.25);
  const CanonicalPath occupied = boolean_pair(thinned, thinned, core::BooleanMode::union_);
  if (occupied.elements.empty()) return std::nullopt;
  const bool spatial = context.parameter_influence || context.parameter_value;
  const auto field = [&](std::string_view property, double base, Point point, const CurveSite* site) {
    return site ? context.value(property, base, point, 0, source, *site) : context.value(property, base, point, 0);
  };
  const auto width_at = [&](Point point, const CurveSite* site) {
    return spatial ? std::clamp(field(core::kOutlineWidth, intent.outline_width, point, site), 0.0, 1.0e9)
                   : intent.outline_width;
  };
  const auto offset_at = [&](Point point, const CurveSite* site) {
    return spatial ? std::clamp(field(core::kOutlineOffset, intent.outline_offset, point, site), -1.0e9, 1.0e9)
                   : intent.outline_offset;
  };
  // Uniform values keep the exact stroke expansion; Fields use the variable one.
  const auto offset_by = [&](const DistanceAt& distance_at) {
    return spatial ? occupied_offset_at(occupied, intent.line_join, context.quality, distance_at, true,
                                        context.fields_read_components ? &source : nullptr)
                   : occupied_offset(occupied, distance_at({}, nullptr), intent.line_join);
  };
  if (intent.outline_mode == core::OutlineOutputMode::contour) return offset_by(offset_at);
  const double width_envelope = spatial && context.maximum_value
      ? std::max(intent.outline_width, context.maximum_value(core::kOutlineWidth, intent.outline_width))
      : intent.outline_width;
  if (width_envelope <= kEpsilon) return std::nullopt;
  // A separated band equals the region band below, which keeps source membership.
  if (intent.separated && !(spatial && context.fields_read_components)) {
    const auto shift = [&](double width) {
      return intent.alignment == core::OutlineAlignment::outside ? width * 0.5
          : intent.alignment == core::OutlineAlignment::inside ? width * -0.5 : 0.0;
    };
    const CanonicalPath centerline = offset_by([&](Point point, const CurveSite* site) {
      return offset_at(point, site) + shift(width_at(point, site));
    });
    if (centerline.elements.empty()) return std::nullopt;
    if (!spatial)
      return core::expand_canonical_stroke(centerline, intent.outline_width, core::StrokeCap::butt,
                                           outline_stroke_join(intent.line_join), 4.0);
    const double tolerance = outline_tolerance(context.quality);
    return variable_band(sample_contours(centerline, tolerance, width_at), intent.line_join,
                         tolerance, [](double width) { return width * 0.5; });
  }
  const auto shift = [&](double width) {
    return intent.alignment == core::OutlineAlignment::outside ? width
        : intent.alignment == core::OutlineAlignment::center ? width * 0.5 : 0.0;
  };
  const auto outer_at = [&](Point point, const CurveSite* site) { return offset_at(point, site) + shift(width_at(point, site)); };
  CanonicalPath outer = offset_by(outer_at);
  if (outer.elements.empty()) return std::nullopt;
  // Field bands thinner than the tolerance vanish: the inner offset passes the
  // outer one there instead of leaving a hairline of near-coincident edges.
  const double tolerance = outline_tolerance(context.quality);
  const CanonicalPath inner = offset_by([&](Point point, const CurveSite* site) {
    const double width = width_at(point, site);
    return spatial && width <= tolerance ? outer_at(point, site) + tolerance : outer_at(point, site) - width;
  });
  if (!inner.elements.empty())
    outer = boolean_pair(outer, inner, core::BooleanMode::difference);
  return outer;
}

}  // namespace vecto::geometry
