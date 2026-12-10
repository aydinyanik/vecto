#include "vecto/geometry/path_gradient.hpp"
#include "vecto/core/gradient_color.hpp"

#include "vecto/core/evaluator.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace vecto::geometry {
namespace {

constexpr std::uint8_t kMaximumLengthDepth = 20;

using point_math::midpoint;

// Document coordinates cannot overflow a squared sum; std::hypot's extra range
// handling dominated arc-length inversion for brushes and Path Length mapping.
double distance(core::Point a, core::Point b) noexcept {
  const double dx = b.x - a.x, dy = b.y - a.y;
  return std::sqrt(dx * dx + dy * dy);
}

struct CubicMeasure final { double chord{}; double polygon{}; };

CubicMeasure measure(const std::array<core::Point, 4>& cubic) noexcept {
  return {distance(cubic[0], cubic[3]),
          distance(cubic[0], cubic[1]) + distance(cubic[1], cubic[2]) +
              distance(cubic[2], cubic[3])};
}

double leaf_speed(const std::array<core::Point, 4>& cubic, double t) noexcept {
  const auto d = point_math::cubic_derivative(cubic[0], cubic[1], cubic[2], cubic[3], t);
  return std::sqrt(d.x * d.x + d.y * d.y);
}

// Arc length of cubic parameters [0, end] by 5-point Gauss-Legendre quadrature.
double leaf_length(const std::array<core::Point, 4>& cubic, double end) noexcept {
  static constexpr std::array<double, 3> abscissa{0.0, 0.5384693101056831, 0.9061798459386640};
  static constexpr std::array<double, 3> weight{0.5688888888888889, 0.4786286704993665, 0.2369268850561891};
  const double half = end * 0.5;
  double sum = weight[0] * leaf_speed(cubic, half);
  for (std::size_t i = 1; i < 3; ++i)
    sum += weight[i] * (leaf_speed(cubic, half - half * abscissa[i]) +
                        leaf_speed(cubic, half + half * abscissa[i]));
  return sum * half;
}

std::pair<std::array<core::Point, 4>, std::array<core::Point, 4>> split_half(
    const std::array<core::Point, 4>& cubic) noexcept {
  const auto p01 = midpoint(cubic[0], cubic[1]);
  const auto p12 = midpoint(cubic[1], cubic[2]);
  const auto p23 = midpoint(cubic[2], cubic[3]);
  const auto p012 = midpoint(p01, p12);
  const auto p123 = midpoint(p12, p23);
  const auto p = midpoint(p012, p123);
  return {{{cubic[0], p01, p012, p}}, {{p, p123, p23, cubic[3]}}};
}

std::pair<std::array<core::Point, 4>, std::array<core::Point, 4>> split_at(
    const std::array<core::Point, 4>& cubic, double t) noexcept {
  const auto lerp = [t](core::Point a, core::Point b) { return point_math::lerp(a, b, t); };
  const auto p01 = lerp(cubic[0], cubic[1]);
  const auto p12 = lerp(cubic[1], cubic[2]);
  const auto p23 = lerp(cubic[2], cubic[3]);
  const auto p012 = lerp(p01, p12);
  const auto p123 = lerp(p12, p23);
  const auto p = lerp(p012, p123);
  return {{{cubic[0], p01, p012, p}}, {{p, p123, p23, cubic[3]}}};
}

std::array<core::Point, 4> cubic_range(
    const std::array<core::Point, 4>& cubic, double t0, double t1) noexcept {
  t0 = std::clamp(t0, 0.0, 1.0);
  t1 = std::clamp(t1, t0, 1.0);
  if (t0 == 0.0 && t1 == 1.0) return cubic;
  const auto left = split_at(cubic, t1).first;
  if (t0 == 0.0 || t1 == 0.0) return left;
  return split_at(left, t0 / t1).second;
}

core::Point evaluate(const std::array<core::Point, 4>& cubic, double t) noexcept {
  return point_math::cubic_point(cubic[0], cubic[1], cubic[2], cubic[3], t);
}

void append_cubic_leaves(ArcLengthSegment& segment,
                         const std::array<core::Point, 4>& cubic,
                         double t0, double t1, double epsilon,
                         std::uint8_t depth, double& cumulative,
                         bool& approximate) {
  const auto value = measure(cubic);
  const bool at_limit = depth >= kMaximumLengthDepth;
  if (value.polygon - value.chord <= epsilon || at_limit) {
    // Quadrature keeps lengths consistent across quality levels; the flatness
    // tolerance only bounds the leaf size used for inversion.
    const double length = leaf_length(cubic, 1.0);
    segment.leaves.push_back(
        {t0, t1, length, cumulative, epsilon, depth, cubic});
    cumulative += length;
    approximate |= at_limit && value.polygon - value.chord > epsilon;
    return;
  }
  const auto [left, right] = split_half(cubic);
  const double middle = (t0 + t1) * 0.5;
  append_cubic_leaves(segment, left, t0, middle, epsilon * 0.5,
                      static_cast<std::uint8_t>(depth + 1), cumulative, approximate);
  append_cubic_leaves(segment, right, middle, t1, epsilon * 0.5,
                      static_cast<std::uint8_t>(depth + 1), cumulative, approximate);
}

ArcLengthSegment make_line(core::Point start, core::Point end,
                           double cumulative) {
  ArcLengthSegment segment;
  segment.kind = ArcLengthSegmentKind::line;
  segment.cubic = {start, start, end, end};
  segment.length = distance(start, end);
  segment.cumulative = cumulative;
  segment.leaves.push_back({0.0, 1.0, segment.length, cumulative, 0.0, 0,
                            segment.cubic});
  return segment;
}

ArcLengthSegment make_cubic(const std::array<core::Point, 4>& cubic,
                            double cumulative, ArcLengthTolerance tolerance,
                            bool& approximate) {
  ArcLengthSegment segment;
  segment.kind = ArcLengthSegmentKind::cubic;
  segment.cubic = cubic;
  segment.cumulative = cumulative;
  const double polygon = measure(cubic).polygon;
  const double epsilon = std::max(tolerance.absolute, tolerance.relative * polygon);
  double leaf_cumulative = cumulative;
  append_cubic_leaves(segment, cubic, 0.0, 1.0, epsilon, 0,
                      leaf_cumulative, approximate);
  segment.length = leaf_cumulative - cumulative;
  return segment;
}

void append_segment(ArcLengthContour& contour, ArcLengthSegment segment) {
  contour.length += segment.length;
  contour.approximate |= false;
  contour.segments.push_back(std::move(segment));
}

std::optional<std::size_t> nondegenerate_segment(
    const ArcLengthContour& contour, double target) noexcept {
  if (contour.segments.empty()) return std::nullopt;
  auto found = std::ranges::lower_bound(contour.segments, target, {},
      [](const ArcLengthSegment& segment) { return segment.cumulative + segment.length; });
  for (; found != contour.segments.end(); ++found) {
    if (found->length > 0.0)
      return static_cast<std::size_t>(found - contour.segments.begin());
  }
  for (std::size_t index = contour.segments.size(); index-- > 0;) {
    if (contour.segments[index].length > 0.0) return index;
  }
  return std::nullopt;
}

PathCoordinate coordinate_in_segment(const ArcLengthContour& contour,
                                     std::size_t contour_index,
                                     std::size_t segment_index,
                                     double target,
                                     ArcLengthTolerance tolerance) noexcept {
  const auto& segment = contour.segments[segment_index];
  const double normalized = contour.length > 0.0 ? target / contour.length : 0.0;
  // Keep authored endpoints exact, including when their first derivative is zero.
  if (target <= segment.cumulative)
    return {contour_index, segment_index, 0.0, normalized, segment.cubic[0],
            segment.length == 0.0};
  if (target >= segment.cumulative + segment.length)
    return {contour_index, segment_index, 1.0, normalized, segment.cubic[3],
            segment.length == 0.0};
  if (segment.kind == ArcLengthSegmentKind::line) {
    const double t = segment.length > 0.0
        ? std::clamp((target - segment.cumulative) / segment.length, 0.0, 1.0)
        : 0.0;
    const auto& a = segment.cubic[0];
    const auto& b = segment.cubic[3];
    return {contour_index, segment_index, t, normalized,
            {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t},
            segment.length == 0.0};
  }

  const auto found = std::ranges::lower_bound(segment.leaves, target, {},
      [](const ArcLengthLeaf& leaf) { return leaf.cumulative + leaf.length; });
  const ArcLengthLeaf* leaf = found == segment.leaves.end() ? &segment.leaves.back() : &*found;
  // Leaves are already flat to the table tolerance. Inside one, solve for the
  // parameter whose Gauss-Legendre arc length matches the leaf's length fraction
  // with safeguarded Newton steps. The leaf endpoints map exactly, so positions
  // stay continuous across leaves and vary smoothly with the curve's shape.
  const double fraction = leaf->length > 0.0
      ? std::clamp((target - leaf->cumulative) / leaf->length, 0.0, 1.0) : 0.0;
  double local = fraction;
  const double total = leaf_length(leaf->cubic, 1.0);
  if (total > 0.0 && fraction > 0.0 && fraction < 1.0) {
    const double goal = fraction * total;
    const double precision = tolerance.inverse_parameter * 1.0e-3 / std::max(leaf->t1 - leaf->t0, 1.0e-300);
    double low = 0.0, high = 1.0;
    for (int iteration = 0; iteration < 24; ++iteration) {
      const double error = leaf_length(leaf->cubic, local) - goal;
      if (error > 0.0) high = local; else low = local;
      const double speed = leaf_speed(leaf->cubic, local);
      double next = speed > 0.0 ? local - error / speed : 0.5 * (low + high);
      if (!(next > low && next < high)) next = 0.5 * (low + high);
      const bool converged = std::abs(next - local) <= precision;
      local = next;
      if (converged) break;
    }
  }
  const double parameter = leaf->t0 + (leaf->t1 - leaf->t0) * local;
  return {contour_index, segment_index, parameter, normalized,
          evaluate(segment.cubic, parameter), false};
}

}  // namespace

ArcLengthTolerance arc_length_tolerance(core::EvaluationQuality quality) noexcept {
  switch (quality) {
    case core::EvaluationQuality::interactive: return {0.25, 1.0e-3, 1.0e-3};
    case core::EvaluationQuality::preview: return {0.025, 1.0e-4, 1.0e-5};
    case core::EvaluationQuality::final: return {0.0025, 1.0e-5, 1.0e-7};
  }
  return {0.025, 1.0e-4, 1.0e-5};
}

ArcLengthTable build_arc_length_table(const core::CanonicalPath& path,
                                      core::EvaluationQuality quality) {
  ArcLengthTable table;
  table.quality = quality;
  table.tolerance = arc_length_tolerance(quality);
  ArcLengthContour* contour = nullptr;
  core::Point current{};
  core::Point start{};
  bool have_current{};

  const auto begin = [&](core::Point point) {
    table.contours.push_back({});
    contour = &table.contours.back();
    current = start = point;
    have_current = true;
  };
  for (std::size_t index = 0; index < path.elements.size(); ++index) {
    const auto& element = path.elements[index];
    if (element.verb == core::PathVerb::move) {
      begin(element.points[0]);
      contour->source_contour = core::path_contour_source(path, index);
      continue;
    }
    if (!have_current || !contour) continue;
    if (contour->source_contour.empty())
      contour->source_contour = core::path_contour_source(path, index);
    if (element.verb == core::PathVerb::line) {
      append_segment(*contour, make_line(current, element.points[0], contour->length));
      current = element.points[0];
      ++table.evaluated_segments;
    } else if (element.verb == core::PathVerb::quadratic) {
      const auto control = element.points[0];
      const auto end = element.points[1];
      const std::array<core::Point, 4> cubic{{
          current,
          {current.x + (control.x - current.x) * (2.0 / 3.0),
           current.y + (control.y - current.y) * (2.0 / 3.0)},
          {end.x + (control.x - end.x) * (2.0 / 3.0),
           end.y + (control.y - end.y) * (2.0 / 3.0)},
          end}};
      bool approximate{};
      append_segment(*contour, make_cubic(cubic, contour->length,
                                          table.tolerance, approximate));
      contour->approximate |= approximate;
      current = end;
      ++table.evaluated_segments;
    } else if (element.verb == core::PathVerb::cubic) {
      const std::array<core::Point, 4> cubic{
          current, element.points[0], element.points[1], element.points[2]};
      bool approximate{};
      append_segment(*contour, make_cubic(cubic, contour->length,
                                          table.tolerance, approximate));
      contour->approximate |= approximate;
      current = element.points[2];
      ++table.evaluated_segments;
    } else if (element.verb == core::PathVerb::close) {
      if (current != start) {
        append_segment(*contour, make_line(current, start, contour->length));
        ++table.evaluated_segments;
      }
      contour->closed = true;
      current = start;
    }
  }
  for (const auto& value : table.contours) {
    table.approximate |= value.approximate;
    for (const auto& segment : value.segments)
      table.accepted_leaves += segment.leaves.size();
  }
  return table;
}

PathCoordinate path_coordinate_at(const ArcLengthTable& table,
                                  std::size_t contour_index,
                                  double normalized_length) noexcept {
  if (table.contours.empty()) return {};
  contour_index = std::min(contour_index, table.contours.size() - 1);
  const auto& contour = table.contours[contour_index];
  const double normalized = std::clamp(normalized_length, 0.0, 1.0);
  if (contour.length <= 0.0) {
    core::Point point{};
    if (!contour.segments.empty()) point = contour.segments.front().cubic[0];
    return {contour_index, 0, 0.0, normalized, point, true};
  }
  const double target = normalized * contour.length;
  const auto segment = nondegenerate_segment(contour, target);
  if (!segment) return {contour_index, 0, 0.0, normalized, {}, true};
  auto result = coordinate_in_segment(contour, contour_index, *segment,
                                      target, table.tolerance);
  result.normalized_length = normalized;
  return result;
}

core::Point path_tangent_at(const ArcLengthTable& table,
                            std::size_t contour_index,
                            double normalized_length) noexcept {
  return path_tangent_at(table, path_coordinate_at(table, contour_index, normalized_length));
}

core::Point path_tangent_at(const ArcLengthTable& table,
                            const PathCoordinate& coordinate) noexcept {
  if (coordinate.contour >= table.contours.size()) return {1.0, 0.0};
  const auto& contour = table.contours[coordinate.contour];
  if (coordinate.segment >= contour.segments.size()) return {1.0, 0.0};
  const auto& cubic = contour.segments[coordinate.segment].cubic;
  const double t = coordinate.parameter;
  const double u = 1.0 - t;
  core::Point tangent{
      3.0 * u * u * (cubic[1].x - cubic[0].x) +
          6.0 * u * t * (cubic[2].x - cubic[1].x) +
          3.0 * t * t * (cubic[3].x - cubic[2].x),
      3.0 * u * u * (cubic[1].y - cubic[0].y) +
          6.0 * u * t * (cubic[2].y - cubic[1].y) +
          3.0 * t * t * (cubic[3].y - cubic[2].y)};
  double length = std::hypot(tangent.x, tangent.y);
  if (length <= 1.0e-12 && (t == 0.0 || t == 1.0)) {
    // A collapsed endpoint handle still has a limiting tangent. Use the first
    // distinct control point in endpoint order, not the whole segment's chord.
    for (std::size_t offset = 1; offset < cubic.size(); ++offset) {
      tangent = t == 0.0
          ? core::Point{cubic[offset].x - cubic[0].x, cubic[offset].y - cubic[0].y}
          : core::Point{cubic[3].x - cubic[3 - offset].x,
                        cubic[3].y - cubic[3 - offset].y};
      length = std::hypot(tangent.x, tangent.y);
      if (length > 1.0e-12) break;
    }
  }
  if (length <= 1.0e-12) {
    tangent = {cubic[3].x - cubic[0].x, cubic[3].y - cubic[0].y};
    length = std::hypot(tangent.x, tangent.y);
  }
  return length > 1.0e-12
      ? core::Point{tangent.x / length, tangent.y / length}
      : core::Point{1.0, 0.0};
}

double normalized_length_at_parameter(const ArcLengthTable& table,
                                      std::size_t contour_index,
                                      std::size_t segment_index,
                                      double parameter) noexcept {
  if (contour_index >= table.contours.size()) return 0.0;
  const auto& contour = table.contours[contour_index];
  if (segment_index >= contour.segments.size() || contour.length <= 0.0)
    return 0.0;
  const auto& segment = contour.segments[segment_index];
  parameter = std::clamp(parameter, 0.0, 1.0);
  double local{};
  if (segment.kind == ArcLengthSegmentKind::line) {
    local = segment.length * parameter;
  } else {
    for (const auto& leaf : segment.leaves) {
      if (parameter >= leaf.t1) {
        local += leaf.length;
      } else if (parameter > leaf.t0) {
        const double width = leaf.t1 - leaf.t0;
        const double local_parameter = width > 0.0
            ? (parameter - leaf.t0) / width : 0.0;
        local += leaf_length(leaf.cubic, local_parameter);
        break;
      } else break;
    }
  }
  return std::clamp((segment.cumulative + local) / contour.length, 0.0, 1.0);
}

core::CanonicalPath path_interval(const ArcLengthTable& table,
                                  std::size_t contour_index,
                                  double normalized_start,
                                  double normalized_end) {
  core::CanonicalPath result;
  if (contour_index >= table.contours.size()) return result;
  const auto& requested_contour = table.contours[contour_index];
  if (normalized_end < normalized_start && requested_contour.closed) {
    auto first = path_interval(table, contour_index, normalized_start, 1.0);
    auto second = path_interval(table, contour_index, 0.0, normalized_end);
    const auto offset = first.elements.size();
    first.elements.insert(first.elements.end(), second.elements.begin(),
                          second.elements.end());
    for (auto source : second.contour_sources) {
      source.first += offset; source.end += offset; first.contour_sources.push_back(std::move(source));
    }
    return first;
  }
  if (normalized_end < normalized_start)
    std::swap(normalized_start, normalized_end);
  const auto first = path_coordinate_at(table, contour_index, normalized_start);
  const auto last = path_coordinate_at(table, contour_index, normalized_end);
  const auto& contour = table.contours[contour_index];
  if (first.degenerate || last.degenerate || first.segment >= contour.segments.size() ||
      last.segment >= contour.segments.size()) return result;
  result.elements.push_back({core::PathVerb::move, {{first.point, {}, {}}}});
  for (std::size_t index = first.segment; index <= last.segment; ++index) {
    const auto& segment = contour.segments[index];
    const double t0 = index == first.segment ? first.parameter : 0.0;
    const double t1 = index == last.segment ? last.parameter : 1.0;
    if (t1 <= t0) continue;
    if (segment.kind == ArcLengthSegmentKind::line) {
      // ArcLengthSegment stores lines in cubic-shaped storage for uniformity,
      // but its parameter is linear. Cubic evaluation here shortens early
      // intervals and creates visible gaps between renderer subpaths.
      const auto& start = segment.cubic[0];
      const auto& finish = segment.cubic[3];
      const core::Point end{start.x + (finish.x - start.x) * t1,
                            start.y + (finish.y - start.y) * t1};
      result.elements.push_back({core::PathVerb::line, {{end, {}, {}}}});
    } else {
      const auto part = cubic_range(segment.cubic, t0, t1);
      result.elements.push_back(
          {core::PathVerb::cubic, {{part[1], part[2], part[3]}}});
    }
  }
  if (!contour.source_contour.empty())
    result.contour_sources.push_back({contour.source_contour, 0, result.elements.size()});
  return result;
}

PremultipliedLinearRgba to_premultiplied_linear(core::Color color) noexcept {
  color = core::color_in_space(color, core::ColorSpace::linear_srgb);
  return {color.alpha * color.red, color.alpha * color.green,
          color.alpha * color.blue, color.alpha};
}

namespace {

bool gradient_stop_before(const core::GradientStop& left,
                          const core::GradientStop& right) noexcept {
  if (left.offset != right.offset) return left.offset < right.offset;
  return left.id.text() < right.id.text();
}

// Samples stops already ordered by gradient_stop_before; `stop` maps an
// element of `stops` to its GradientStop.
template <typename Stops, typename StopOf>
PremultipliedLinearRgba sample_sorted_stops(
    const core::PathLengthMaterialIntent& material, const Stops& stops,
    StopOf stop, double normalized_length) noexcept {
  const double coordinate = material.reverse ? 1.0 - normalized_length
                                             : normalized_length;
  const double u = core::apply_gradient_ramp_window(coordinate, core::gradient_ramp_window(material),
                                                    material.extend);
  const auto upper = std::upper_bound(stops.begin(), stops.end(), u,
      [&](double value, const auto& item) { return value < stop(item).offset; });
  if (upper == stops.begin()) return to_premultiplied_linear(stop(*upper).color);
  if (upper == stops.end()) return to_premultiplied_linear(stop(stops.back()).color);
  const auto& right = stop(*upper);
  const auto& left = stop(*(upper - 1));
  const double width = right.offset - left.offset;
  const double amount = width > 0.0 ? core::gradient_stop_blend(right, (u - left.offset) / width) : 1.0;
  return to_premultiplied_linear(
      core::interpolate_gradient_color(left.color, right.color, amount, material.interpolation, material.longest_hue_route));
}

}  // namespace

PreparedPathGradient prepare_path_gradient(
    const core::PathLengthMaterialIntent& material) {
  PreparedPathGradient result{&material, {}};
  result.stops.reserve(material.stops.size());
  for (const auto& stop : material.stops) result.stops.push_back(&stop);
  std::ranges::sort(result.stops, [](const auto* left, const auto* right) {
    return gradient_stop_before(*left, *right);
  });
  return result;
}

PremultipliedLinearRgba sample_path_gradient(
    const PreparedPathGradient& gradient, double normalized_length) noexcept {
  if (gradient.material == nullptr ||
      gradient.material->kind == core::PathLengthMaterialKind::unknown ||
      gradient.stops.empty())
    return {};
  return sample_sorted_stops(*gradient.material, gradient.stops,
      [](const core::GradientStop* stop) -> const core::GradientStop& { return *stop; },
      normalized_length);
}

PremultipliedLinearRgba sample_path_gradient(
    const core::PathLengthMaterialIntent& material,
    double normalized_length) noexcept {
  if (material.kind == core::PathLengthMaterialKind::unknown || material.stops.empty())
    return {};
  // Authored stops are usually already ordered; sample them in place and only
  // allocate a sorted view when they are not.
  if (std::is_sorted(material.stops.begin(), material.stops.end(), gradient_stop_before))
    return sample_sorted_stops(material, material.stops,
        [](const core::GradientStop& stop) -> const core::GradientStop& { return stop; },
        normalized_length);
  return sample_path_gradient(prepare_path_gradient(material), normalized_length);
}

std::vector<double> path_gradient_stop_coordinates(const core::PathLengthMaterialIntent& material) {
  std::vector<double> result;
  const auto window = core::gradient_ramp_window(material);
  const double scale = window.scale > 0.0 ? window.scale : 1.0;
  const bool pad = material.extend == core::GradientExtendMode::pad;
  // Repeat/Reflect slide by Offset before Spread; Pad turns its colors after it.
  const double shift = pad ? 0.0 : window.offset;
  const double turn = pad ? window.offset - std::floor(window.offset) : 0.0;
  // Ramp positions where a stop or the Pad turn seam lands.
  std::vector<double> marks;
  for (const auto& stop : material.stops) marks.push_back(stop.offset + turn - std::floor(stop.offset + turn));
  if (turn > 0.0) marks.push_back(turn);
  // The extended ramp argument at length t is (t - pivot) / scale + pivot - shift.
  const auto ramp_at = [&](double t) { return (t - window.pivot) / scale + window.pivot - shift; };
  const double low = std::min(ramp_at(0.0), ramp_at(1.0)), high = std::max(ramp_at(0.0), ramp_at(1.0));
  const double first = std::floor(low), periods = std::ceil(high) - first;
  if (!std::isfinite(periods) || periods * static_cast<double>(marks.size() + 1U) > 4096.0) return result;
  const auto push = [&](double v) {
    const double t = (v + shift - window.pivot) * scale + window.pivot;
    if (t >= 0.0 && t <= 1.0) result.push_back(material.reverse ? 1.0 - t : t);
  };
  for (double period = first; period <= first + periods; ++period) {
    push(period);
    if (pad && period != 0.0) continue;
    const bool mirrored = material.extend == core::GradientExtendMode::reflect &&
        std::fmod(std::abs(period), 2.0) == 1.0;
    for (const double mark : marks) push(period + (mirrored ? 1.0 - mark : mark));
  }
  return result;
}

core::Color to_document_color(PremultipliedLinearRgba color) noexcept {
  const double alpha = std::clamp(color.alpha, 0.0, 1.0);
  return {alpha > 0 ? color.red / alpha : 0.0,
          alpha > 0 ? color.green / alpha : 0.0,
          alpha > 0 ? color.blue / alpha : 0.0, alpha, core::ColorSpace::linear_srgb};
}

struct ArcLengthTableCache::Entry final {
  std::weak_ptr<const core::CanonicalPath> path;
  const core::CanonicalPath* identity{};
  core::EvaluationQuality quality{core::EvaluationQuality::preview};
  std::shared_ptr<const ArcLengthTable> table;
  std::uint64_t sequence{};
};

ArcLengthTableCache::ArcLengthTableCache(std::size_t maximum_entries) noexcept
    : maximum_entries_(std::max<std::size_t>(1, maximum_entries)) {}
ArcLengthTableCache::~ArcLengthTableCache() = default;

std::shared_ptr<const ArcLengthTable> ArcLengthTableCache::get(
    const std::shared_ptr<const core::CanonicalPath>& path,
    core::EvaluationQuality quality, bool* cache_hit) {
  if (cache_hit) *cache_hit = false;
  if (!path) return {};
  prune();
  const auto found = std::ranges::find_if(entries_, [&](const Entry& entry) {
    return entry.identity == path.get() && entry.quality == quality &&
           entry.path.lock() == path;
  });
  if (found != entries_.end()) {
    found->sequence = ++sequence_;
    if (cache_hit) *cache_hit = true;
    return found->table;
  }
  auto table = std::make_shared<const ArcLengthTable>(
      build_arc_length_table(*path, quality));
  entries_.push_back({path, path.get(), quality, table, ++sequence_});
  ++builds_;
  while (entries_.size() > maximum_entries_) {
    const auto victim = std::ranges::min_element(
        entries_, {}, [](const Entry& entry) { return entry.sequence; });
    if (victim == entries_.end()) break;
    entries_.erase(victim);
  }
  return table;
}

void ArcLengthTableCache::prune() noexcept {
  std::erase_if(entries_, [](const Entry& entry) { return entry.path.expired(); });
}
void ArcLengthTableCache::clear() noexcept { entries_.clear(); }
std::size_t ArcLengthTableCache::size() const noexcept { return entries_.size(); }
std::uint64_t ArcLengthTableCache::builds() const noexcept { return builds_; }

}  // namespace vecto::geometry
