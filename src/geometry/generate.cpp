#include "vecto/geometry/generate.hpp"
#include "generate_extend.hpp"
#include "generate_cross_cut.hpp"
#include "generate_vertex_bevel.hpp"
#include "generate_bezier_handles.hpp"
#include "generate_edge_highlight.hpp"

#include "generate_convex_hull.hpp"
#include "generate_topology.hpp"
#include "generate_trim.hpp"
#include "field_spaced_resample.hpp"
#include "generate_interpolation.hpp"
#include "curve_sites.hpp"
#include "set_transfer.hpp"
#include "generate_path_outline.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::GenerateModifierIntent;
using core::PathElement;
using core::PathVerb;
using core::Point;

struct FlatContour final {
  std::vector<Point> points;
  // True only at authoritative source-segment anchors. Adaptive cubic samples
  // stay false so Rounding never invents corners along smooth curves.
  std::vector<bool> anchors;
  std::vector<std::size_t> elements;
  std::size_t closing_element{};
  bool closed{};
};

constexpr double kEpsilon = 1e-9;

using point_math::add;
using point_math::cross;
using point_math::dot;
using point_math::length;
using point_math::lerp;
using point_math::mul;
using point_math::sub;
using point_math::update_bounds;
Point unit(Point value) {
  const double magnitude = length(value);
  return magnitude > kEpsilon ? mul(value, 1.0 / magnitude) : Point{};
}
Point left_normal(Point value) { const Point u = unit(value); return {-u.y, u.x}; }

double line_distance(Point p, Point a, Point b) {
  const Point edge = sub(b, a);
  const Point offset = sub(p, a);
  const double squared = dot(edge, edge);
  const double t = squared > 0.0 ? std::clamp(dot(offset, edge) / squared, 0.0, 1.0) : 0.0;
  return length(sub(offset, mul(edge, t)));
}

void flatten_cubic(Point p0, Point p1, Point p2, Point p3, double tolerance,
                   int depth, std::vector<Point>& output,
                   const GenerateEvaluationContext* context,
                   std::string_view property, std::uint32_t& sample_index) {
  const auto is_flat = [&](const std::array<Point, 4>& p) {
    double local_tolerance = tolerance;
    if (context && (context->parameter_influence || context->parameter_value)) {
      const Point midpoint = point_math::cubic_point(p[0], p[1], p[2], p[3], 0.5);
      local_tolerance = std::max(0.001, context->value(property, tolerance, midpoint, sample_index++));
    }
    return line_distance(p[1], p[0], p[3]) <= local_tolerance &&
           line_distance(p[2], p[0], p[3]) <= local_tolerance;
  };
  const auto emit_piece = [&](const std::array<Point, 4>& p) { output.push_back(p[3]); return true; };
  point_math::subdivide_cubic(std::array{p0, p1, p2, p3}, depth, 14, true, is_flat, emit_piece,
                              [](Point a, Point b) { return lerp(a, b, 0.5); });
}

std::vector<CurveSite> contour_sites(const FlatContour& contour) {
  return polyline_sites(contour.points, contour.anchors, contour.elements, contour.closed);
}

// Splits each edge while `value(midpoint, site)` departs from the mean of its ends by
// more than `tolerance`, at most 8 times, as variable-width outlines do.
template <class Value>
FlatContour refine_field_contour(const FlatContour& contour, double tolerance, Value&& value) {
  FlatContour result;
  result.closed = contour.closed;
  result.closing_element = contour.closing_element;
  const auto& points = contour.points;
  const auto sites = contour_sites(contour);
  std::vector<Point> values;
  values.reserve(points.size());
  for (std::size_t index = 0; index < points.size(); ++index) values.push_back(value(points[index], sites[index]));
  const auto push = [&](Point point, bool anchor, std::size_t element) {
    result.points.push_back(point); result.anchors.push_back(anchor); result.elements.push_back(element);
  };
  const auto split = [&](auto&& self, Point a, CurveSite site_a, Point value_a, Point b, CurveSite site_b,
                         Point value_b, std::size_t element, int depth) -> void {
    if (depth >= 8 || std::hypot(b.x - a.x, b.y - a.y) <= 4.0 * tolerance) return;
    const Point middle{(a.x + b.x) * 0.5, (a.y + b.y) * 0.5};
    const auto site = edge_site(site_a, site_b, 0.5);
    const Point value_m = value(middle, site);
    if (std::hypot(value_m.x - (value_a.x + value_b.x) * 0.5, value_m.y - (value_a.y + value_b.y) * 0.5) <= tolerance)
      return;
    self(self, a, site_a, value_a, middle, site, value_m, element, depth + 1);
    push(middle, false, element);
    self(self, middle, site, value_m, b, site_b, value_b, element, depth + 1);
  };
  const std::size_t edges = contour.closed ? points.size() : points.size() - 1;
  for (std::size_t index = 0; index < points.size(); ++index) {
    push(points[index], contour.anchors[index], contour.elements[index]);
    if (index >= edges) continue;
    const std::size_t next = (index + 1) % points.size();
    const std::size_t element = next == 0 ? contour.closing_element : contour.elements[next];
    split(split, points[index], sites[index], values[index], points[next], sites[next], values[next], element, 0);
  }
  return result;
}

std::vector<FlatContour> flatten_path(
    const CanonicalPath& path, double tolerance,
    const GenerateEvaluationContext* context = nullptr,
    std::string_view property = {}) {
  std::uint32_t sample_index{};
  std::vector<FlatContour> contours;
  FlatContour current;
  Point cursor{};
  auto finish = [&] {
    if (current.points.size() >= (current.closed ? 3U : 2U))
      contours.push_back(std::move(current));
    current = {};
  };
  for (std::size_t index = 0; index < path.elements.size(); ++index) {
    const auto& element = path.elements[index];
    const auto component_context = context ? context->for_component(path, index) : GenerateEvaluationContext{};
    switch (element.verb) {
      case PathVerb::move:
        finish(); current.points.push_back(element.points[0]); current.anchors.push_back(true);
        current.elements.push_back(index);
        cursor = element.points[0];
        break;
      case PathVerb::line:
        if (current.points.empty()) {
          current.points.push_back(cursor); current.anchors.push_back(true);
        }
        current.points.push_back(element.points[0]); current.anchors.push_back(true);
        current.elements.resize(current.points.size(), index);
        cursor = element.points[0];
        break;
      case PathVerb::quadratic: {
        if (current.points.empty()) break;
        const Point control = element.points[0], end = element.points[1];
        const Point c1 = lerp(cursor, control, 2.0 / 3.0);
        const Point c2 = lerp(end, control, 2.0 / 3.0);
        const std::size_t before = current.points.size();
        flatten_cubic(cursor, c1, c2, end, std::max(0.01, tolerance), 0,
                      current.points, context ? &component_context : nullptr, property, sample_index);
        current.anchors.resize(current.points.size(), false);
        current.elements.resize(current.points.size(), index);
        if (current.points.size() > before) current.anchors.back() = true;
        cursor = end; break;
      }
      case PathVerb::cubic:
        if (!current.points.empty()) {
          const std::size_t before = current.points.size();
          flatten_cubic(cursor, element.points[0], element.points[1], element.points[2],
                        std::max(0.01, tolerance), 0, current.points,
                        context ? &component_context : nullptr, property, sample_index);
          current.anchors.resize(current.points.size(), false);
          current.elements.resize(current.points.size(), index);
          if (current.points.size() > before) current.anchors.back() = true;
          cursor = element.points[2];
        }
        break;
      case PathVerb::close:
        current.closed = true;
        current.closing_element = index;
        if (current.points.size() > 1 &&
            length(sub(current.points.front(), current.points.back())) < kEpsilon) {
          current.points.pop_back();
          current.anchors.pop_back();
          current.elements.pop_back();
        }
        finish(); break;
    }
  }
  finish();
  return contours;
}

void append_contour(CanonicalPath& path, std::vector<Point> points, bool closed) {
  if (closed && points.size() > 1 && length(sub(points.front(), points.back())) < kEpsilon)
    points.pop_back();
  if (points.size() < (closed ? 3U : 2U)) return;
  path.elements.push_back({PathVerb::move, {{points.front(), {}, {}}}});
  for (std::size_t index = 1; index < points.size(); ++index)
    path.elements.push_back({PathVerb::line, {{points[index], {}, {}}}});
  if (closed) path.elements.push_back({PathVerb::close, {}});
}

CanonicalPath make_path(std::vector<Point> points, bool closed) {
  CanonicalPath path;
  append_contour(path, std::move(points), closed);
  update_bounds(path);
  return path;
}

#include "generate_smooth_resample.inc"

// `distance_at`, when set, reads each source point's distance (Field-driven
// Path Offset); offset edges then follow the varying distance between points.
std::vector<Point> offset_polyline(const std::vector<Point>& source, bool closed,
                                   double distance, core::GenerateLineJoin join,
                                   const std::function<double(std::size_t)>& distance_at = {}) {
  std::vector<Point> points;
  std::vector<double> distances;
  points.reserve(source.size());
  for (std::size_t index = 0; index < source.size(); ++index) {
    const Point point = source[index];
    if (points.empty() || length(sub(point, points.back())) > kEpsilon) {
      points.push_back(point);
      distances.push_back(distance_at ? distance_at(index) : distance);
    }
  }
  if (closed && points.size() > 1 &&
      length(sub(points.front(), points.back())) <= kEpsilon) {
    points.pop_back(); distances.pop_back();
  }
  if (points.size() < (closed ? 3U : 2U) ||
      std::ranges::all_of(distances, [](double value) { return std::abs(value) < kEpsilon; }))
    return points;

  if (closed) {
    double signed_area{};
    for (std::size_t index = 0; index < points.size(); ++index) {
      const Point a = points[index], b = points[(index + 1) % points.size()];
      signed_area += cross(a, b);
    }
    // Positive authored distance means outside regardless of contour winding.
    // A positive-area contour has its interior on the left, so its outward
    // offset is on the right.
    if (signed_area > 0.0) for (auto& value : distances) value = -value;
  }

  const std::size_t count = points.size();
  std::vector<Point> output;
  const auto append = [&](Point point) {
    if (output.empty() || length(sub(point, output.back())) > kEpsilon)
      output.push_back(point);
  };
  const auto edge = [&](std::size_t from, std::size_t to) {
    return unit(sub(points[to % count], points[from % count]));
  };
  const auto intersection = [](Point first, Point first_direction,
                               Point second, Point second_direction)
      -> std::optional<Point> {
    const double denominator = cross(first_direction, second_direction);
    if (std::abs(denominator) <= 1.0e-10) return std::nullopt;
    return add(first, mul(first_direction,
        cross(sub(second, first), second_direction) / denominator));
  };

  // Direction of the offset edge from -> to, which tilts when distances differ.
  const auto offset_edge = [&](std::size_t from, std::size_t to) {
    const Point normal = left_normal(edge(from, to));
    return unit(sub(add(points[to % count], mul(normal, distances[to % count])),
                    add(points[from % count], mul(normal, distances[from % count]))));
  };
  for (std::size_t index = 0; index < count; ++index) {
    const double offset = distances[index];
    if (!closed && index == 0) {
      append(add(points[index], mul(left_normal(edge(0, 1)), offset)));
      continue;
    }
    if (!closed && index + 1 == count) {
      append(add(points[index], mul(left_normal(edge(index - 1, index)), offset)));
      continue;
    }
    const std::size_t previous = (index + count - 1) % count;
    const Point previous_direction = edge(previous, index);
    const Point next_direction = edge(index, (index + 1) % count);
    const Point previous_offset = add(points[index],
        mul(left_normal(previous_direction), offset));
    const Point next_offset = add(points[index],
        mul(left_normal(next_direction), offset));
    const double turn = cross(previous_direction, next_direction);
    const auto joined = distance_at
        ? intersection(previous_offset, offset_edge(previous, index),
                       next_offset, offset_edge(index, index + 1))
        : intersection(previous_offset, previous_direction,
                       next_offset, next_direction);
    if (std::abs(turn) <= 1.0e-7) {
      append(joined.value_or(mul(add(previous_offset, next_offset), 0.5)));
      continue;
    }
    const bool outer = turn * offset < 0.0;
    if (!outer) {
      // The inner join is where the offset edges cross only while that lies on both of them.
      // Past a short edge (a cusp, or a notch narrower than the distance) the crossing lands
      // far outside; going through the vertex instead leaves a loop inside the offset region,
      // which the evaluator resolves away for closed results.
      const double previous_length = length(sub(points[index], points[previous]));
      const double next_length = length(sub(points[(index + 1) % count], points[index]));
      if (joined && -dot(sub(*joined, previous_offset), previous_direction) <= previous_length + kEpsilon &&
          dot(sub(*joined, next_offset), next_direction) <= next_length + kEpsilon) {
        append(*joined);
        continue;
      }
      append(previous_offset);
      if (closed) append(points[index]);
      append(next_offset);
      continue;
    }
    if (join == core::GenerateLineJoin::bevel) {
      append(previous_offset); append(next_offset); continue;
    }
    if (join == core::GenerateLineJoin::miter && joined) {
      const double miter = length(sub(*joined, points[index]));
      if (miter <= std::abs(offset) * 10.0) {
        append(*joined); continue;
      }
      append(previous_offset); append(next_offset); continue;
    }
    // A turn within one arc step (a flattened curve) joins at the offset edges' crossing; two
    // points per vertex would double a curve's points on every repeated offset.
    if (join == core::GenerateLineJoin::round && joined && std::abs(turn) <= std::sin(std::numbers::pi / 16.0) &&
        dot(previous_direction, next_direction) > 0.0) {
      append(*joined);
      continue;
    }
    if (join == core::GenerateLineJoin::round) {
      double start_angle = std::atan2(previous_offset.y - points[index].y,
                                      previous_offset.x - points[index].x);
      double end_angle = std::atan2(next_offset.y - points[index].y,
                                    next_offset.x - points[index].x);
      double sweep = end_angle - start_angle;
      if (turn > 0.0) while (sweep < 0.0) sweep += 2.0 * std::numbers::pi;
      else while (sweep > 0.0) sweep -= 2.0 * std::numbers::pi;
      // Never turn a tiny adaptive-flattening angle into an almost complete
      // circle. A maximum 11.25-degree chord keeps the generated contour
      // visibly continuous while the segment budget remains authoritative.
      const int steps = std::max(1, static_cast<int>(
          std::ceil(std::abs(sweep) / (std::numbers::pi / 16.0))));
      for (int step = 0; step <= steps; ++step) {
        const double angle = start_angle + sweep * static_cast<double>(step) / steps;
        append(add(points[index], {std::cos(angle) * std::abs(offset),
                                   std::sin(angle) * std::abs(offset)}));
      }
      continue;
    }
    append(previous_offset); append(next_offset);
  }
  if (closed && output.size() > 1 &&
      length(sub(output.front(), output.back())) <= kEpsilon) output.pop_back();
  return output;
}

std::optional<std::vector<Point>> adaptive_uniform_resample(
    const std::vector<Point>& points, bool closed, double spacing,
    const GenerateEvaluationContext& context, const CanonicalPath& path,
    const FlatContour& contour, std::size_t max_segments) {
  if (!context.parameter_influence && !context.parameter_value)
    return uniform_spaced_resample(points, closed, spacing, max_segments, kEpsilon);
  const auto sites = contour_sites(contour);
  return field_spaced_resample(points, closed, spacing,
      [&](std::size_t edge, Point midpoint, std::uint32_t sample) {
        return context.value("resampler.spacing", spacing, midpoint, sample, path,
                             site_on_edge(points, sites, edge, midpoint));
      });
}

void append_path(GenerateResult& result, CanonicalPath path, GenerateRole role,
                 std::size_t max_segments, std::size_t& used,
                 std::optional<std::size_t> source_index = std::nullopt) {
  const std::size_t segments = static_cast<std::size_t>(std::ranges::count_if(
      path.elements, [](const PathElement& element) {
        return element.verb != PathVerb::move && element.verb != PathVerb::close;
      }));
  if (used + segments > max_segments) { result.overflow = true; return; }
  used += segments;
  if (!path.elements.empty())
    result.paths.push_back({std::move(path), role, source_index});
}

// One source segment of a flattened contour: the element ending it, or the close
// element for the closing segment, which ends at the contour's start anchor.
struct ContourSegment final {
  std::size_t element{};
  bool closing{};
};

Point element_end(const PathElement& element) {
  if (element.verb == PathVerb::quadratic) return element.points[1];
  if (element.verb == PathVerb::cubic) return element.points[2];
  return element.points[0];
}

// The source segments of `contour` in order; empty when it does not start at a
// move. A closing segment of no length is left out, as flattening drops it.
std::vector<ContourSegment> contour_segments(const CanonicalPath& source, const FlatContour& contour) {
  std::vector<ContourSegment> segments;
  const std::size_t move = contour.elements.front();
  if (move >= source.elements.size() || source.elements[move].verb != PathVerb::move) return segments;
  std::size_t element = move + 1;
  for (; element < source.elements.size(); ++element) {
    const auto verb = source.elements[element].verb;
    if (verb == PathVerb::move || verb == PathVerb::close) break;
    segments.push_back({element, false});
  }
  if (!contour.closed || segments.empty()) return segments;
  if (element >= source.elements.size() || source.elements[element].verb != PathVerb::close) return {};
  const Point origin = source.elements[move].points[0];
  if (length(sub(element_end(source.elements[segments.back().element]), origin)) >= kEpsilon)
    segments.push_back({element, true});
  return segments;
}

// Whether each segment lies between two members of the Input's point set. Empty
// when the Input names no point set or every anchor of the contour is a member.
std::vector<bool> selected_contour_segments(const CanonicalPath& source, const FlatContour& contour,
                                            const std::vector<ContourSegment>& segments,
                                            const GenerateEvaluationContext& context) {
  if (!context.input_held || segments.empty()) return {};
  const std::size_t move = contour.elements.front();
  std::vector<bool> selected(segments.size());
  bool any_held = false;
  for (std::size_t index = 0; index < segments.size(); ++index) {
    const std::size_t start = index == 0 ? move : segments[index - 1].element;
    const std::size_t end = segments[index].closing ? move : segments[index].element;
    selected[index] = !context.input_held(source, start) && !context.input_held(source, end);
    any_held = any_held || !selected[index];
  }
  if (!any_held) return {};
  return selected;
}

// Resampler under a point set: each run of selected segments resamples as one open
// run that keeps its two end anchors; every other segment keeps its source element.
// Nullopt past `budget` output segments.
std::optional<CanonicalPath> resampled_runs(const CanonicalPath& source, const FlatContour& contour,
                                            const std::vector<ContourSegment>& segments,
                                            const std::vector<bool>& selected,
                                            const GenerateModifierIntent& intent,
                                            const GenerateEvaluationContext& context, std::size_t budget) {
  const std::size_t count = segments.size();
  const std::size_t move = contour.elements.front();
  const Point origin = source.elements[move].points[0];
  const auto end_of = [&](std::size_t index) {
    return segments[index].closing ? origin : element_end(source.elements[segments[index].element]);
  };
  const auto start_of = [&](std::size_t index) { return index == 0 ? origin : end_of(index - 1); };
  const auto start_element = [&](std::size_t index) { return index == 0 ? move : segments[index - 1].element; };
  // Flattened points inside each explicit segment, contiguous in contour order.
  std::vector<std::pair<std::size_t, std::size_t>> inside(count, {0, 0});
  for (std::size_t at = 0; at < contour.points.size(); ++at) {
    if (contour.anchors[at] || contour.elements[at] <= move) continue;
    const std::size_t index = contour.elements[at] - move - 1;
    if (index >= count || segments[index].closing) continue;
    if (inside[index].first == inside[index].second) inside[index] = {at, at + 1};
    else inside[index].second = at + 1;
  }
  // A closed contour starts at a kept segment, so no run wraps past its first anchor.
  std::size_t first = 0;
  if (contour.closed && selected.front() && selected.back())
    first = static_cast<std::size_t>(std::ranges::find(selected, false) - selected.begin());
  CanonicalPath path;
  std::size_t produced{};
  path.elements.push_back({PathVerb::move, {{start_of(first), {}, {}}}});
  // Set while the path ends in lines of a resampled run.
  bool ends_in_run_line = false;
  const auto keep = [&](std::size_t index) {
    if (segments[index].closing) path.elements.push_back({PathVerb::line, {{origin, {}, {}}}});
    else path.elements.push_back(source.elements[segments[index].element]);
    ++produced;
    ends_in_run_line = false;
  };
  const bool smooth = intent.resample_mode == core::ResampleMode::smooth_uniform;
  for (std::size_t step = 0; step < count;) {
    const std::size_t index = (first + step) % count;
    if (!selected[index]) {
      keep(index);
      ++step;
      if (produced > budget) return std::nullopt;
      continue;
    }
    FlatContour run;
    const auto push = [&](Point point, bool anchor, std::size_t element) {
      run.points.push_back(point);
      run.anchors.push_back(anchor);
      run.elements.push_back(element);
    };
    push(start_of(index), true, start_element(index));
    const std::size_t run_start = step;
    for (; step < count && selected[(first + step) % count]; ++step) {
      const std::size_t member = (first + step) % count;
      for (auto at = inside[member].first; at < inside[member].second; ++at)
        push(contour.points[at], false, segments[member].element);
      push(end_of(member), true, segments[member].element);
    }
    auto sampled = intent.resample_mode == core::ResampleMode::adaptive
        ? std::optional{run.points}
        : adaptive_uniform_resample(run.points, false, intent.spacing, context, source, run, budget - produced);
    if (!sampled) return std::nullopt;
    if (sampled->size() < 2) {
      // A run without length keeps its segments.
      for (auto at = run_start; at < step; ++at) keep((first + at) % count);
      if (produced > budget) return std::nullopt;
      continue;
    }
    sampled->front() = run.points.front();
    sampled->back() = run.points.back();
    produced += sampled->size() - 1;
    if (produced > budget) return std::nullopt;
    if (smooth) {
      const auto curve = smooth_resampled_path(*sampled, false);
      path.elements.insert(path.elements.end(), curve.elements.begin() + 1, curve.elements.end());
    } else {
      for (std::size_t at = 1; at < sampled->size(); ++at)
        path.elements.push_back({PathVerb::line, {{(*sampled)[at], {}, {}}}});
    }
    ends_in_run_line = !smooth;
  }
  if (contour.closed) {
    // A resampled last line onto the first anchor is the closing segment itself.
    const auto& last = path.elements.back();
    if (ends_in_run_line && path.elements.size() > 2 &&
        length(sub(last.points[0], path.elements.front().points[0])) < kEpsilon)
      path.elements.pop_back();
    path.elements.push_back({PathVerb::close, {}});
  }
  update_bounds(path);
  return path;
}

Point project_extrude_point(Point point, const GenerateModifierIntent& intent,
                            double distance, double direction) {
  const double radians = direction * std::numbers::pi / 180.0;
  const Point shift{std::cos(radians) * distance, std::sin(radians) * distance};
  if (intent.projection == core::ExtrudeProjection::parallel) return add(point, shift);
  const double ratio = std::clamp(distance / intent.focal_length, 0.0, 0.95);
  return lerp(add(point, shift), intent.vanishing_point, ratio);
}

GenerateResult evaluate_generate_operation(const std::vector<CanonicalPath>& input,
                                           const GenerateModifierIntent& intent,
                                           std::size_t max_output_segments,
                                           const GenerateEvaluationContext& context) {
  if (intent.kind == core::GenerateModifierKind::edge_highlight)
    return evaluate_edge_highlight(input, intent.highlight, max_output_segments, context);
  if (intent.kind == core::GenerateModifierKind::trim)
    return evaluate_trim(input, intent, max_output_segments, context);
  if (intent.kind == core::GenerateModifierKind::cross_cut)
    return evaluate_cross_cut(input, intent, max_output_segments, context);
  if (intent.kind == core::GenerateModifierKind::vertex_bevel)
    return with_source_sets(input, evaluate_vertex_bevel(input, intent.vertex_bevel, max_output_segments, context), intent);
  if (intent.kind == core::GenerateModifierKind::bezier_handles)
    return evaluate_bezier_handles(input, intent.bezier_handles, max_output_segments, context);
  if (intent.kind == core::GenerateModifierKind::extend_curve)
    return with_source_sets(input, evaluate_extend_curve(input, intent, max_output_segments, context), intent);
  if (intent.kind == core::GenerateModifierKind::convex_hull)
    return evaluate_convex_hull(input, max_output_segments, context.quality);
  if (intent.kind == core::GenerateModifierKind::connect_nearest)
    return evaluate_connect_nearest(input, {}, intent, max_output_segments);
  GenerateResult result;
  std::size_t used{};
  if (intent.kind >= core::GenerateModifierKind::symmetry)
    return with_source_sets(input, evaluate_generate_topology(input, intent, max_output_segments, context), intent);
  // Rebuilt outputs keep the sets of their source (set_transfer.hpp).
  const auto carry = [&](std::size_t first, const CanonicalPath& from) {
    const std::array sources{&from};
    for (auto index = first; index < result.paths.size(); ++index)
      if (result.paths[index].role == GenerateRole::primary) transfer_sets(sources, result.paths[index].path, intent.id);
  };
  for (std::size_t source_index = 0; source_index < input.size(); ++source_index) {
    const auto& source = input[source_index];
    const auto first_output = result.paths.size();
    if (intent.kind == core::GenerateModifierKind::path_outline) {
      if (auto outline = evaluate_path_outline(source, intent, context))
        append_path(result, std::move(*outline), GenerateRole::primary, max_output_segments, used);
      carry(first_output, source);
      continue;
    }
    // A closed source offsets as its filled region: clean outlines with holes, which stay
    // stable when offset again. Open paths keep the polyline offset below.
    if (intent.kind == core::GenerateModifierKind::path_offset && !source.elements.empty() &&
        std::ranges::count(source.elements, PathVerb::move, &PathElement::verb) ==
            std::ranges::count(source.elements, PathVerb::close, &PathElement::verb)) {
      OutlineDistanceAt distance_at;
      if (context.parameter_influence || context.parameter_value)
        distance_at = [&](Point point, const CurveSite* site) {
          const auto index = static_cast<std::uint32_t>(source_index);
          return std::clamp(site ? context.value(core::kGenerateDistance, intent.distance, point, index, source, *site)
                                 : context.value(core::kGenerateDistance, intent.distance, point, index), -1.0e9, 1.0e9);
        };
      if (auto region = offset_filled_region(source, intent.line_join, intent.distance, context.quality, distance_at,
                                             !context.fast_field_detail, context.fields_read_components))
        append_path(result, std::move(*region), GenerateRole::primary, max_output_segments, used, source_index);
      else result.valid_empty = true;  // an inset past the shape's width leaves nothing
      carry(first_output, source);
      continue;
    }
    if (intent.kind == core::GenerateModifierKind::rounding) {
      // Radius Fields are sampled at each corner, not once for the whole input.
      std::function<double(Point, std::size_t)> radius_at;
      if (context.parameter_influence || context.parameter_value)
        radius_at = [&](Point corner, std::size_t element) {
          return context.value(core::kRoundingRadius, intent.radius, corner,
                               static_cast<std::uint32_t>(source_index), source, element);
        };
      std::function<bool(std::size_t)> held;
      if (context.input_held) held = [&](std::size_t element) { return context.input_held(source, element); };
      append_path(result, core::round_all_path_corners(
          source, intent.radius, intent.shared_limit, intent.id, radius_at, held), GenerateRole::primary,
          max_output_segments, used, source_index);
      continue;
    }
    // Extrude Distance/Direction Fields are read at every projected point. The
    // input index keeps Random Fields constant across one object.
    const bool spatial_fields = context.parameter_influence || context.parameter_value;
    const auto sample = static_cast<std::uint32_t>(source_index);
    const auto extrude_point = [&](Point point, CurveSite site) {
      if (!spatial_fields) return project_extrude_point(point, intent, intent.distance, intent.direction);
      return project_extrude_point(point, intent,
          std::clamp(context.value(core::kGenerateDistance, intent.distance, point, sample, source, site), 1.0e-6, 1.0e9),
          context.value(core::kExtrudeDirection, intent.direction, point, sample, source, site));
    };
    // Smooth Per Point detail splits Path Offset and Extrude edges where their Fields vary.
    const bool refine = spatial_fields && !context.fast_field_detail &&
        (intent.kind == core::GenerateModifierKind::path_offset || intent.kind == core::GenerateModifierKind::extrude);
    if (intent.kind == core::GenerateModifierKind::extrude &&
        intent.extrude_show_rear && !refine) {
      CanonicalPath projected = source;
      std::size_t previous{};
      for (std::size_t at = 0; at < projected.elements.size(); ++at) {
        auto& element = projected.elements[at];
        const int count = element.verb == PathVerb::cubic ? 3 :
            element.verb == PathVerb::quadratic ? 2 :
            (element.verb == PathVerb::move || element.verb == PathVerb::line ? 1 : 0);
        if (element.verb == PathVerb::move) previous = at;
        for (int index = 0; index < count; ++index)
          element.points[index] = extrude_point(element.points[index], {previous, at, (index + 1.0) / count});
        if (count) previous = at;
      }
      update_bounds(projected);
      append_path(result, std::move(projected), GenerateRole::secondary,
                  max_output_segments, used);
    }
    // Object-space flattening, never view-dependent. Final quality flattens
    // Path Offset and Extrude sides more finely, where only smoothness depends
    // on it; when that would exceed the output limit it keeps the preview's
    // tolerance, so an export never fails where the preview succeeds. The
    // Resampler uses its own authored tolerance.
    constexpr double kPreviewFlatten = 0.35, kFinalFlatten = 0.1;
    const bool resampler = intent.kind == core::GenerateModifierKind::resampler;
    const bool adaptive_tolerance = resampler &&
        intent.resample_mode == core::ResampleMode::adaptive &&
        context.parameter_influence;
    const auto flatten = [&](double tolerance) {
      return flatten_path(source, tolerance, adaptive_tolerance ? &context : nullptr,
                          adaptive_tolerance ? "resampler.tolerance" : std::string_view{});
    };
    const bool finer = !resampler && context.quality == core::EvaluationQuality::final &&
        (intent.kind == core::GenerateModifierKind::path_offset ||
         intent.kind == core::GenerateModifierKind::extrude);
    double tolerance = resampler ? intent.tolerance : finer ? kFinalFlatten : kPreviewFlatten;
    auto contours = flatten(tolerance);
    if (finer) {
      std::size_t points{};
      for (const auto& contour : contours) points += contour.points.size();
      if (points > max_output_segments - std::min(used, max_output_segments))
        contours = flatten(tolerance = kPreviewFlatten);
    }
    if (refine) {
      for (auto& contour : contours)
        contour = refine_field_contour(contour, tolerance, [&](Point point, CurveSite site) {
          if (intent.kind == core::GenerateModifierKind::extrude) return extrude_point(point, site);
          return Point{context.value(core::kGenerateDistance, intent.distance, point, sample, source, site), 0.0};
        });
      // The rear follows the split sides.
      if (intent.kind == core::GenerateModifierKind::extrude && intent.extrude_show_rear)
        for (const auto& contour : contours) {
          auto projected = contour.points;
          const auto sites = contour_sites(contour);
          for (std::size_t at = 0; at < projected.size(); ++at) projected[at] = extrude_point(projected[at], sites[at]);
          // The rear takes the sets its unprojected points carry.
          auto rear = make_path(std::move(projected), contour.closed), front = make_path(contour.points, contour.closed);
          transfer_sets(std::array{&source}, front, intent.id);
          rear.selections = std::move(front.selections);
          append_path(result, std::move(rear), GenerateRole::secondary, max_output_segments, used);
        }
    }
    for (const auto& contour : contours) {
      const auto& points = contour.points;
      if (points.size() < (contour.closed ? 3U : 2U)) continue;
      switch (intent.kind) {
        case core::GenerateModifierKind::path_offset: {
          // Distance Fields are read at every flattened point with its source component.
          std::function<double(std::size_t)> distance_at;
          const auto sites = spatial_fields ? contour_sites(contour) : std::vector<CurveSite>{};
          if (spatial_fields)
            distance_at = [&](std::size_t index) {
              return std::clamp(context.value(core::kGenerateDistance, intent.distance, points[index], sample, source,
                                              sites[index]), -1.0e9, 1.0e9);
            };
          append_path(result, make_path(offset_polyline(points, contour.closed,
              intent.distance, intent.line_join, distance_at), contour.closed), GenerateRole::primary,
              max_output_segments, used, source_index);
          break;
        }
        case core::GenerateModifierKind::path_outline: break;
        case core::GenerateModifierKind::extrude: {
          if (!intent.extrude_show_sides) break;
          auto projected = points;
          const auto sites = contour_sites(contour);
          for (std::size_t at = 0; at < projected.size(); ++at) projected[at] = extrude_point(projected[at], sites[at]);
          const std::size_t edges = contour.closed ? points.size() : points.size() - 1;
          for (std::size_t edge = 0; edge < edges; ++edge) {
            const std::size_t next = (edge + 1) % points.size();
            append_path(result, make_path({points[edge], points[next], projected[next],
                                           projected[edge]}, true), GenerateRole::tertiary,
                        max_output_segments, used);
          }
          break;
        }
        case core::GenerateModifierKind::resampler: {
          // A point set resamples only the segments between two of its members.
          const auto segments = context.input_held ? contour_segments(source, contour)
                                                   : std::vector<ContourSegment>{};
          if (const auto selected = selected_contour_segments(source, contour, segments, context);
              !selected.empty()) {
            auto path = resampled_runs(source, contour, segments, selected, intent, context,
                                       max_output_segments - used);
            if (!path) {
              result.overflow = true;
              return result;
            }
            append_path(result, std::move(*path), GenerateRole::primary,
                        max_output_segments, used, source_index);
            break;
          }
          auto sampled =intent.resample_mode != core::ResampleMode::adaptive
              ? adaptive_uniform_resample(points, contour.closed, intent.spacing,
                                          context, source, contour, max_output_segments - used)
              : std::optional{points};
          if (!sampled) {
            result.overflow = true;
            return result;
          }
          const bool smooth = intent.resample_mode == core::ResampleMode::smooth_uniform;
          if (smooth && !sampled->empty() &&
              sampled->size() - (contour.closed ? 0 : 1) > max_output_segments - used) {
            result.overflow = true;
            return result;
          }
          auto path = smooth ? smooth_resampled_path(*sampled, contour.closed)
                             : make_path(std::move(*sampled), contour.closed);
          append_path(result, std::move(path), GenerateRole::primary,
                       max_output_segments, used, source_index);
          break;
        }
        case core::GenerateModifierKind::rounding:
        case core::GenerateModifierKind::vertex_bevel:
        case core::GenerateModifierKind::bezier_handles:
          break;
        case core::GenerateModifierKind::trim:
        case core::GenerateModifierKind::overlap_trim:
          break;
        case core::GenerateModifierKind::sdf_blend:
        case core::GenerateModifierKind::grid_split:
        case core::GenerateModifierKind::symmetry:
        case core::GenerateModifierKind::subdivide:
        case core::GenerateModifierKind::segmentize:
        case core::GenerateModifierKind::interpolate:
        case core::GenerateModifierKind::weld:
        case core::GenerateModifierKind::bridge:
        case core::GenerateModifierKind::close_gaps:
        case core::GenerateModifierKind::triangulate:
        case core::GenerateModifierKind::delaunay:
        case core::GenerateModifierKind::flow_trails:
        case core::GenerateModifierKind::convex_hull:
        case core::GenerateModifierKind::extend_curve:
        case core::GenerateModifierKind::connect_nearest:
        case core::GenerateModifierKind::cloner:
        case core::GenerateModifierKind::automata:
        case core::GenerateModifierKind::circle_packing:
        case core::GenerateModifierKind::puzzle:
        case core::GenerateModifierKind::cross_cut:
        case core::GenerateModifierKind::differential_growth:
        case core::GenerateModifierKind::diffusion_limited_aggregation:
        case core::GenerateModifierKind::eden_growth:
        case core::GenerateModifierKind::edge_highlight:
        case core::GenerateModifierKind::halftone:
        case core::GenerateModifierKind::speed_lines:
        case core::GenerateModifierKind::image_trace:
        case core::GenerateModifierKind::knife:
        case core::GenerateModifierKind::maze_solution:
        case core::GenerateModifierKind::maze:
        case core::GenerateModifierKind::minimum_spanning_tree:
        case core::GenerateModifierKind::morph:
        case core::GenerateModifierKind::packing:
        case core::GenerateModifierKind::particle_system:
        case core::GenerateModifierKind::physarum:
        case core::GenerateModifierKind::point_loom:
        case core::GenerateModifierKind::shortest_path:
        case core::GenerateModifierKind::space_colonization:
        case core::GenerateModifierKind::trail:
        case core::GenerateModifierKind::repeat:
        case core::GenerateModifierKind::repeat_step:
        case core::GenerateModifierKind::transform:
          break;
      }
      if (result.overflow) return result;
    }
    if ((intent.kind == core::GenerateModifierKind::path_offset ||
         intent.kind == core::GenerateModifierKind::resampler) &&
        result.paths.size() > first_output) {
      // Contours of one filled source (including holes) are one paint object.
      auto& combined = result.paths[first_output].path;
      combined.fill_rule = source.fill_rule;
      for (auto index = first_output + 1; index < result.paths.size(); ++index) {
        const auto& part = result.paths[index].path;
        combined.elements.insert(combined.elements.end(),
                                 part.elements.begin(), part.elements.end());
      }
      update_bounds(combined);
      result.paths.resize(first_output + 1);
    }
    carry(first_output, source);
  }
  return result;
}

}  // namespace

GenerateResult evaluate_generate(const std::vector<CanonicalPath>& input,
                                 const GenerateModifierIntent& intent,
                                 std::size_t max_output_segments,
                                 const GenerateEvaluationContext& context) {
  if (intent.kind == core::GenerateModifierKind::interpolate)
    return evaluate_interpolate(input, intent, max_output_segments, context);
  auto result = evaluate_generate_operation(input, intent, max_output_segments, context);
  // Resampler, Subdivide and Segmentize rebuild their curves through their new anchors.
  if (generate_kind_interpolates(intent.kind))
    interpolate_generate_result(result, intent, max_output_segments, context);
  return result;
}

std::vector<CanonicalPath> clip_open_path_to_rect(const CanonicalPath& path,
                                                    core::Rect rect) {
  std::vector<CanonicalPath> output;
  const auto clip_line = [&](Point start, Point end)
      -> std::optional<std::pair<Point, Point>> {
    const Point delta = sub(end, start);
    double enter = 0.0;
    double leave = 1.0;
    const auto boundary = [&](double p, double q) {
      if (std::abs(p) <= kEpsilon) return q >= 0.0;
      const double amount = q / p;
      if (p < 0.0) enter = std::max(enter, amount);
      else leave = std::min(leave, amount);
      return enter <= leave;
    };
    if (!boundary(-delta.x, start.x - rect.x) ||
        !boundary(delta.x, rect.x + rect.width - start.x) ||
        !boundary(-delta.y, start.y - rect.y) ||
        !boundary(delta.y, rect.y + rect.height - start.y)) return std::nullopt;
    return std::pair{lerp(start, end, enter), lerp(start, end, leave)};
  };
  for (const auto& contour : flatten_path(path, 0.25)) {
    if (contour.closed) continue;
    std::vector<Point> fragment;
    const auto flush = [&] {
      if (fragment.size() > 1)
        output.push_back(make_path(std::move(fragment), false));
      fragment.clear();
    };
    for (std::size_t index = 1; index < contour.points.size(); ++index) {
      const auto clipped = clip_line(contour.points[index - 1],
                                     contour.points[index]);
      if (!clipped) {
        flush();
        continue;
      }
      if (fragment.empty() || length(sub(fragment.back(), clipped->first)) > kEpsilon)
        fragment.push_back(clipped->first);
      fragment.push_back(clipped->second);
      if (length(sub(clipped->second, contour.points[index])) > kEpsilon) flush();
    }
    flush();
  }
  return output;
}

std::vector<CanonicalPath> make_grid_cells(const GenerateModifierIntent& intent) {
  std::vector<CanonicalPath> cells;
  cells.reserve(static_cast<std::size_t>(intent.columns) * intent.rows);
  const double left = -intent.grid_width * 0.5, top = -intent.grid_height * 0.5;
  const double width = intent.grid_width / intent.columns;
  const double height = intent.grid_height / intent.rows;
  for (std::uint32_t row = 0; row < intent.rows; ++row) {
    for (std::uint32_t column = 0; column < intent.columns; ++column) {
      const double x = left + width * column, y = top + height * row;
      cells.push_back(make_path({{x, y}, {x + width, y}, {x + width, y + height},
                                 {x, y + height}}, true));
    }
  }
  return cells;
}

CanonicalPath transform_grid_piece(const CanonicalPath& path,
                                   const GenerateModifierIntent& intent,
                                   std::uint32_t cell_index) {
  std::uint32_t state = intent.seed ^ (0x9e3779b9U * (cell_index + 1U));
  auto random = [&state]() {
    state ^= state << 13U; state ^= state >> 17U; state ^= state << 5U;
    return static_cast<double>(state) / std::numeric_limits<std::uint32_t>::max();
  };
  const Point offset{(random() * 2.0 - 1.0) * intent.random_offset.x,
                     (random() * 2.0 - 1.0) * intent.random_offset.y};
  const double shaped = std::pow(random(), std::pow(2.0, intent.random_scale_bias * 4.0));
  const double scale = std::max(0.01, 1.0 + (shaped * 2.0 - 1.0) * intent.random_scale);
  const double angle = (random() * 2.0 - 1.0) * intent.random_rotation *
      std::numbers::pi / 180.0;
  CanonicalPath result = path;
  const Point center{path.bounds.x + path.bounds.width * 0.5,
                     path.bounds.y + path.bounds.height * 0.5};
  const double cosine = std::cos(angle), sine = std::sin(angle);
  for (auto& element : result.elements) {
    const int count = element.verb == PathVerb::cubic ? 3 :
        element.verb == PathVerb::quadratic ? 2 :
        (element.verb == PathVerb::move || element.verb == PathVerb::line ? 1 : 0);
    for (int index = 0; index < count; ++index) {
      const Point local = mul(sub(element.points[index], center), scale);
      element.points[index] = add(add(center,
          {local.x * cosine - local.y * sine,
           local.x * sine + local.y * cosine}), offset);
    }
  }
  update_bounds(result);
  return result;
}

}  // namespace vecto::geometry
