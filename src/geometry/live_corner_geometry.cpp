#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/point_population.hpp"
#include "point_selection_geometry.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

constexpr double kEpsilon = 1.0e-10;
constexpr std::size_t kMetricSamples = 96;

using geometry::point_math::add;
using geometry::point_math::cross;
using geometry::point_math::dot;
using geometry::point_math::length;
using geometry::point_math::lerp;
using geometry::point_math::mul;
using geometry::point_math::sub;

std::optional<Point> unit(Point value) noexcept {
  const double magnitude = length(value);
  if (!(magnitude > kEpsilon) || !is_finite(magnitude)) return std::nullopt;
  return mul(value, 1.0 / magnitude);
}

struct Cubic final {
  Point p0{}, p1{}, p2{}, p3{};
  bool straight{};
};

Point cubic_point(const Cubic& value, double t) noexcept {
  return geometry::point_math::cubic_point(value.p0, value.p1, value.p2, value.p3, t);
}
Point edge_point(const Cubic& value, double t) noexcept {
  return value.straight ? lerp(value.p0, value.p3, t)
                        : cubic_point(value, t);
}
Point cubic_derivative(const Cubic& value, double t) noexcept {
  return geometry::point_math::cubic_derivative(value.p0, value.p1, value.p2, value.p3, t);
}
Point cubic_second_derivative(const Cubic& value, double t) noexcept {
  return geometry::point_math::cubic_second_derivative(value.p0, value.p1, value.p2, value.p3, t);
}

Cubic segment_cubic(const PathContourIntent& contour, std::size_t index) {
  const auto& start = contour.anchors[index];
  const auto& end = contour.anchors[(index + 1) % contour.anchors.size()];
  Cubic result;
  result.p0 = start.position;
  result.p1 = start.outgoing ? add(start.position, *start.outgoing) : start.position;
  result.p3 = end.position;
  result.p2 = end.incoming ? add(end.position, *end.incoming) : end.position;
  result.straight = !start.outgoing && !end.incoming;
  return result;
}

struct CubicMetric final {
  Cubic curve;
  std::array<double, kMetricSamples + 1> cumulative{};
  double total{};

  explicit CubicMetric(Cubic source) : curve(source) {
    Point previous = source.p0;
    for (std::size_t sample = 1; sample <= kMetricSamples; ++sample) {
      const double t = static_cast<double>(sample) / kMetricSamples;
      const Point next = source.straight ? lerp(source.p0, source.p3, t)
                                         : cubic_point(source, t);
      cumulative[sample] = cumulative[sample - 1] + length(sub(next, previous));
      previous = next;
    }
    total = cumulative.back();
  }

  [[nodiscard]] double parameter_at(double distance) const noexcept {
    if (distance <= 0.0 || total <= kEpsilon) return 0.0;
    if (distance >= total) return 1.0;
    const auto upper = std::upper_bound(cumulative.begin(), cumulative.end(), distance);
    const std::size_t right = static_cast<std::size_t>(upper - cumulative.begin());
    const std::size_t left = right - 1;
    const double span = cumulative[right] - cumulative[left];
    const double fraction = span > kEpsilon
        ? (distance - cumulative[left]) / span : 0.0;
    return (static_cast<double>(left) + fraction) / kMetricSamples;
  }
};

struct ContourData final {
  const PathContourIntent* contour{};
  std::vector<CubicMetric> edges;
};

std::vector<ContourData> contour_data(const PathIntent& path) {
  std::vector<ContourData> result;
  result.reserve(path.contours.size());
  for (const auto& contour : path.contours) {
    ContourData data{&contour, {}};
    data.edges.reserve(contour.segments.size());
    for (std::size_t edge = 0; edge < contour.segments.size(); ++edge)
      data.edges.emplace_back(segment_cubic(contour, edge));
    result.push_back(std::move(data));
  }
  return result;
}

struct Candidate final {
  const PathAnchorIntent* anchor{};
  std::size_t contour{};
  std::size_t index{};
  Point toward_previous{};
  Point toward_next{};
  double coefficient{};
};

std::optional<Point> tangent_at_cusp(const Cubic& edge, bool incoming) noexcept {
  if (incoming) {
    if (auto value = unit(sub(edge.p2, edge.p3))) return value;
    if (auto value = unit(sub(edge.p1, edge.p3))) return value;
    return unit(sub(edge.p0, edge.p3));
  }
  if (auto value = unit(sub(edge.p1, edge.p0))) return value;
  if (auto value = unit(sub(edge.p2, edge.p0))) return value;
  return unit(sub(edge.p3, edge.p0));
}

std::optional<Candidate> corner_candidate(
    const std::vector<ContourData>& data, std::size_t contour_index,
    std::size_t anchor_index) noexcept {
  if (contour_index >= data.size()) return std::nullopt;
  const auto& contour = *data[contour_index].contour;
  const std::size_t count = contour.anchors.size();
  if (anchor_index >= count || count < 2 ||
      (!contour.closed && (anchor_index == 0 || anchor_index + 1 == count)))
    return std::nullopt;
  const auto& anchor = contour.anchors[anchor_index];
  if (anchor.type == PathPointType::smooth ||
      anchor.type == PathPointType::symmetric)
    return std::nullopt;
  const std::size_t incoming_index = (anchor_index + count - 1) % count;
  if (incoming_index >= data[contour_index].edges.size() ||
      anchor_index >= data[contour_index].edges.size()) return std::nullopt;
  const auto previous = tangent_at_cusp(
      data[contour_index].edges[incoming_index].curve, true);
  const auto next = tangent_at_cusp(
      data[contour_index].edges[anchor_index].curve, false);
  if (!previous || !next) return std::nullopt;
  const double angle = std::acos(std::clamp(dot(*previous, *next), -1.0, 1.0));
  if (!(angle > 1.0e-8) || !(std::numbers::pi - angle > 1.0e-8))
    return std::nullopt;
  const double coefficient = 1.0 / std::tan(angle * 0.5);
  if (!(coefficient > kEpsilon) || !is_finite(coefficient)) return std::nullopt;
  return Candidate{&anchor, contour_index, anchor_index, *previous, *next,
                   coefficient};
}

struct SelectionAnalysis final {
  std::vector<Candidate> candidates;
  double shared_maximum{std::numeric_limits<double>::infinity()};
  std::unordered_map<std::string, double> individual_maximum;
  std::optional<double> shared_requested;
  std::optional<double> individual_requested;
};

std::optional<SelectionAnalysis> analyze(
    const PathIntent& path, std::span<const Uuid> requested) {
  if (requested.empty()) return std::nullopt;
  const auto data = contour_data(path);
  std::unordered_set<std::string> unique;
  SelectionAnalysis result;
  for (const auto& id : requested) {
    if (!unique.insert(id.text()).second) continue;
    bool found{};
    for (std::size_t contour = 0; contour < path.contours.size() && !found; ++contour) {
      const auto& anchors = path.contours[contour].anchors;
      const auto anchor = std::ranges::find(anchors, id, &PathAnchorIntent::id);
      if (anchor == anchors.end()) continue;
      found = true;
      const std::size_t index = static_cast<std::size_t>(anchor - anchors.begin());
      if (auto candidate = corner_candidate(data, contour, index)) {
        result.individual_maximum.emplace(id.text(),
            std::numeric_limits<double>::infinity());
        result.candidates.push_back(*candidate);
      }
    }
    if (!found) return std::nullopt;
  }
  if (result.candidates.empty()) return std::nullopt;

  std::unordered_map<std::string, const Candidate*> selected;
  for (const auto& candidate : result.candidates)
    selected.emplace(candidate.anchor->id.text(), &candidate);

  for (std::size_t contour_index = 0; contour_index < data.size(); ++contour_index) {
    const auto& contour = *data[contour_index].contour;
    for (std::size_t edge = 0; edge < data[contour_index].edges.size(); ++edge) {
      const std::size_t end = contour.closed ? (edge + 1) % contour.anchors.size()
                                             : edge + 1;
      const auto start_selected = selected.find(contour.anchors[edge].id.text());
      const auto end_selected = selected.find(contour.anchors[end].id.text());
      const Candidate* start = start_selected == selected.end() ? nullptr
                                                                 : start_selected->second;
      const Candidate* finish = end_selected == selected.end() ? nullptr
                                                                : end_selected->second;
      const double coefficient = (start ? start->coefficient : 0.0) +
                                 (finish ? finish->coefficient : 0.0);
      if (coefficient == 0.0) continue;
      double fixed_trim{};
      if (!start && contour.anchors[edge].corner_radius) {
        if (const auto fixed = corner_candidate(data, contour_index, edge))
          fixed_trim += *contour.anchors[edge].corner_radius * fixed->coefficient;
      }
      if (!finish && contour.anchors[end].corner_radius) {
        if (const auto fixed = corner_candidate(data, contour_index, end))
          fixed_trim += *contour.anchors[end].corner_radius * fixed->coefficient;
      }
      const double available = data[contour_index].edges[edge].total - fixed_trim;
      result.shared_maximum = std::min(result.shared_maximum,
                                       available / coefficient);
      const double individual_available =
          ((start && finish) || result.candidates.size() > 1)
              ? available * 0.5 : available;
      if (start) {
        auto& maximum = result.individual_maximum[start->anchor->id.text()];
        maximum = std::min(maximum, individual_available / start->coefficient);
      }
      if (finish) {
        auto& maximum = result.individual_maximum[finish->anchor->id.text()];
        maximum = std::min(maximum, individual_available / finish->coefficient);
      }
    }
  }

  std::vector<double> radii;
  radii.reserve(result.candidates.size());
  for (const auto& candidate : result.candidates)
    radii.push_back(candidate.anchor->corner_radius.value_or(0.0));
  if (std::ranges::all_of(radii, [&](double value) { return value == radii.front(); }))
    result.shared_requested = radii.front();
  const double requested_radius = *std::ranges::max_element(radii);
  bool represents_individual = true;
  for (std::size_t index = 0; index < radii.size(); ++index) {
    const auto& candidate = result.candidates[index];
    const double expected = std::min(requested_radius,
        result.individual_maximum[candidate.anchor->id.text()]);
    if (std::abs(radii[index] - expected) >
        1.0e-9 * std::max({1.0, std::abs(radii[index]), std::abs(expected)})) {
      represents_individual = false;
      break;
    }
  }
  if (represents_individual) result.individual_requested = requested_radius;
  return result;
}

struct Subcurve final { Cubic curve; };

std::pair<Cubic, Cubic> split_cubic(const Cubic& value, double t) noexcept {
  const Point p01 = lerp(value.p0, value.p1, t);
  const Point p12 = lerp(value.p1, value.p2, t);
  const Point p23 = lerp(value.p2, value.p3, t);
  const Point p012 = lerp(p01, p12, t);
  const Point p123 = lerp(p12, p23, t);
  const Point midpoint = lerp(p012, p123, t);
  return {Cubic{value.p0, p01, p012, midpoint, value.straight},
          Cubic{midpoint, p123, p23, value.p3, value.straight}};
}

std::optional<Cubic> cubic_subcurve(const Cubic& value, double start,
                                    double end) noexcept {
  if (!(end - start > 1.0e-12)) return std::nullopt;
  if (value.straight) {
    const Point first = lerp(value.p0, value.p3, start);
    const Point last = lerp(value.p0, value.p3, end);
    return Cubic{first, first, last, last, true};
  }
  if (start <= 0.0 && end >= 1.0) return value;
  auto left = split_cubic(value, std::clamp(end, 0.0, 1.0)).first;
  if (start <= 0.0) return left;
  const double local = end > 0.0 ? std::clamp(start / end, 0.0, 1.0) : 0.0;
  return split_cubic(left, local).second;
}

std::optional<Point> tangent(const Cubic& value, double t) noexcept {
  if (auto result = unit(cubic_derivative(value, t))) return result;
  const double delta = 1.0e-5;
  const Point before = cubic_point(value, std::max(0.0, t - delta));
  const Point after = cubic_point(value, std::min(1.0, t + delta));
  return unit(sub(after, before));
}

struct OffsetSample final { Point point{}, derivative{}, tangent{}; };
std::optional<OffsetSample> offset_sample(const Cubic& value, double t,
                                          double radius, double side) noexcept {
  const Point derivative = value.straight ? sub(value.p3, value.p0)
                                         : cubic_derivative(value, t);
  const double speed = length(derivative);
  if (!(speed > kEpsilon)) return std::nullopt;
  const Point direction = mul(derivative, 1.0 / speed);
  const Point second = value.straight ? Point{} : cubic_second_derivative(value, t);
  const Point direction_derivative = mul(
      sub(second, mul(direction, dot(direction, second))), 1.0 / speed);
  const Point normal{-direction.y, direction.x};
  const Point normal_derivative{-direction_derivative.y, direction_derivative.x};
  return OffsetSample{
      add(edge_point(value, t), mul(normal, radius * side)),
      add(derivative, mul(normal_derivative, radius * side)), direction};
}

struct SolvedCorner final {
  double incoming_t{}, outgoing_t{};
  Point incoming_tangent{}, outgoing_tangent{};
  double handle{};
};

std::optional<SolvedCorner> solve_curved_corner(
    const Cubic& incoming, const Cubic& outgoing, double radius,
    double incoming_seed, double outgoing_seed, double incoming_minimum,
    double outgoing_maximum) noexcept {
  if (incoming.straight && outgoing.straight) return std::nullopt;
  const auto incoming_cusp = tangent(incoming, 1.0);
  const auto outgoing_cusp = tangent(outgoing, 0.0);
  if (!incoming_cusp || !outgoing_cusp) return std::nullopt;
  const double turn = cross(*incoming_cusp, *outgoing_cusp);
  if (std::abs(turn) <= 1.0e-12) return std::nullopt;
  const double side = std::copysign(1.0, turn);
  const double coordinate_scale = std::max({radius, length(incoming.p0),
      length(incoming.p1), length(incoming.p2), length(incoming.p3),
      length(outgoing.p1), length(outgoing.p2), length(outgoing.p3)});
  const double tolerance = radius * 1.0e-9 +
      256.0 * std::numeric_limits<double>::epsilon() * coordinate_scale;
  double incoming_t = incoming_seed;
  double outgoing_t = outgoing_seed;
  std::optional<OffsetSample> incoming_sample;
  std::optional<OffsetSample> outgoing_sample;
  for (int iteration = 0; iteration <= 20; ++iteration) {
    incoming_sample = offset_sample(incoming, incoming_t, radius, side);
    outgoing_sample = offset_sample(outgoing, outgoing_t, radius, side);
    if (!incoming_sample || !outgoing_sample) return std::nullopt;
    const Point residual = sub(incoming_sample->point, outgoing_sample->point);
    const double residual_length = length(residual);
    if (residual_length <= tolerance) break;
    if (iteration == 20) return std::nullopt;
    const double determinant = cross(incoming_sample->derivative,
                                     outgoing_sample->derivative);
    const double derivative_scale = length(incoming_sample->derivative) *
                                    length(outgoing_sample->derivative);
    if (!(derivative_scale > 0.0) ||
        std::abs(determinant) <= derivative_scale * 1.0e-8)
      return std::nullopt;
    const double incoming_step =
        -cross(residual, outgoing_sample->derivative) / determinant;
    const double outgoing_step =
        cross(incoming_sample->derivative, residual) / determinant;
    bool accepted{};
    for (int search = 0; search < 14; ++search) {
      const double fraction = std::ldexp(1.0, -search);
      const double next_incoming = incoming_t + incoming_step * fraction;
      const double next_outgoing = outgoing_t + outgoing_step * fraction;
      if (next_incoming < incoming_minimum - 1.0e-12 || next_incoming > 1.0 + 1.0e-12 ||
          next_outgoing < -1.0e-12 || next_outgoing > outgoing_maximum + 1.0e-12)
        continue;
      const double bounded_incoming = std::clamp(next_incoming, incoming_minimum, 1.0);
      const double bounded_outgoing = std::clamp(next_outgoing, 0.0, outgoing_maximum);
      const auto next_first = offset_sample(incoming, bounded_incoming, radius, side);
      const auto next_second = offset_sample(outgoing, bounded_outgoing, radius, side);
      if (!next_first || !next_second ||
          length(sub(next_first->point, next_second->point)) >= residual_length)
        continue;
      incoming_t = bounded_incoming;
      outgoing_t = bounded_outgoing;
      accepted = true;
      break;
    }
    if (!accepted) return std::nullopt;
  }
  if (!incoming_sample || !outgoing_sample) return std::nullopt;
  const double sweep = std::atan2(cross(incoming_sample->tangent,
                                        outgoing_sample->tangent),
                                  dot(incoming_sample->tangent,
                                      outgoing_sample->tangent));
  if (std::copysign(1.0, sweep) != side || std::abs(sweep) <= 1.0e-10 ||
      std::abs(sweep) >= std::numbers::pi) return std::nullopt;
  const double handle = 4.0 / 3.0 * radius * std::tan(std::abs(sweep) / 4.0);
  if (!is_finite(handle)) return std::nullopt;
  return SolvedCorner{incoming_t, outgoing_t, incoming_sample->tangent,
                      outgoing_sample->tangent, handle};
}

void include_point(Point point, Rect& bounds, bool& first) noexcept {
  if (first) { bounds = {point.x, point.y, 0.0, 0.0}; first = false; return; }
  const double right = std::max(bounds.x + bounds.width, point.x);
  const double bottom = std::max(bounds.y + bounds.height, point.y);
  bounds.x = std::min(bounds.x, point.x);
  bounds.y = std::min(bounds.y, point.y);
  bounds.width = right - bounds.x;
  bounds.height = bottom - bounds.y;
}

void include_cubic_extrema(const Cubic& curve, Rect& bounds, bool& first) noexcept {
  geometry::point_math::include_cubic_extrema(bounds, first, {curve.p0, curve.p1, curve.p2, curve.p3});
}

CanonicalPath evaluate_live(const PathIntent& path, const Uuid& selection_owner = {}) {
  const auto data = contour_data(path);
  CanonicalPath output;
  output.fill_rule = path.even_odd ? FillRule::even_odd : FillRule::non_zero;
  Rect bounds{};
  bool first_bound = true;

  for (std::size_t contour_index = 0; contour_index < data.size(); ++contour_index) {
    const auto& contour = *data[contour_index].contour;
    if (contour.anchors.empty()) continue;
    const std::size_t count = contour.anchors.size();
    std::vector<std::optional<Candidate>> candidates(count);
    std::vector<double> scales(count, 1.0);
    for (std::size_t anchor = 0; anchor < count; ++anchor) {
      if (!contour.anchors[anchor].corner_radius ||
          *contour.anchors[anchor].corner_radius <= 0.0) continue;
      candidates[anchor] = corner_candidate(data, contour_index, anchor);
    }
    for (std::size_t edge = 0; edge < data[contour_index].edges.size(); ++edge) {
      const std::size_t end = contour.closed ? (edge + 1) % count : edge + 1;
      const double start_trim = candidates[edge]
          ? *contour.anchors[edge].corner_radius * candidates[edge]->coefficient : 0.0;
      const double end_trim = candidates[end]
          ? *contour.anchors[end].corner_radius * candidates[end]->coefficient : 0.0;
      const double available = data[contour_index].edges[edge].total;
      if (start_trim + end_trim <= available || start_trim + end_trim <= kEpsilon)
        continue;
      if (start_trim == end_trim) {
        const double ratio = available / (start_trim + end_trim);
        if (candidates[edge]) scales[edge] = std::min(scales[edge], ratio);
        if (candidates[end]) scales[end] = std::min(scales[end], ratio);
      } else if (start_trim > end_trim && end_trim < available) {
        if (candidates[end] && end_trim > 0.0)
          scales[end] = std::min(scales[end], 1.0);
        if (candidates[edge]) scales[edge] = std::min(
            scales[edge], (available - end_trim) / start_trim);
      } else if (end_trim > start_trim && start_trim < available) {
        if (candidates[edge] && start_trim > 0.0)
          scales[edge] = std::min(scales[edge], 1.0);
        if (candidates[end]) scales[end] = std::min(
            scales[end], (available - start_trim) / end_trim);
      } else {
        const double ratio = available / (start_trim + end_trim);
        if (candidates[edge]) scales[edge] = std::min(scales[edge], ratio);
        if (candidates[end]) scales[end] = std::min(scales[end], ratio);
      }
    }

    struct Trim final { double start{}, end{}; };
    std::vector<Trim> trims(data[contour_index].edges.size());
    for (std::size_t edge = 0; edge < trims.size(); ++edge) {
      const std::size_t end = contour.closed ? (edge + 1) % count : edge + 1;
      const auto& metric = data[contour_index].edges[edge];
      const double start_distance = candidates[edge]
          ? *contour.anchors[edge].corner_radius * candidates[edge]->coefficient * scales[edge]
          : 0.0;
      const double end_distance = candidates[end]
          ? *contour.anchors[end].corner_radius * candidates[end]->coefficient * scales[end]
          : 0.0;
      trims[edge] = {metric.parameter_at(start_distance),
                     metric.parameter_at(std::max(0.0, metric.total - end_distance))};
      trims[edge].end = std::max(trims[edge].start, trims[edge].end);
    }

    std::vector<std::optional<SolvedCorner>> solved(count);
    for (std::size_t anchor = 0; anchor < count; ++anchor) {
      if (!candidates[anchor]) continue;
      const std::size_t incoming = (anchor + count - 1) % count;
      solved[anchor] = solve_curved_corner(
          data[contour_index].edges[incoming].curve,
          data[contour_index].edges[anchor].curve,
          *contour.anchors[anchor].corner_radius * scales[anchor],
          trims[incoming].end, trims[anchor].start,
          trims[incoming].start, trims[anchor].end);
    }
    // A nonlinear solution may move beyond a neighboring trim. Falling back at
    // both ends preserves a valid, non-overlapping topology deterministically.
    for (std::size_t edge = 0; edge < trims.size(); ++edge) {
      const std::size_t end = contour.closed ? (edge + 1) % count : edge + 1;
      const double start_t = solved[edge] ? solved[edge]->outgoing_t : trims[edge].start;
      const double end_t = solved[end] ? solved[end]->incoming_t : trims[edge].end;
      if (start_t > end_t) { solved[edge].reset(); solved[end].reset(); }
    }

    const auto exit_point = [&](std::size_t anchor) {
      const double parameter = solved[anchor] ? solved[anchor]->outgoing_t
                                              : trims[anchor].start;
      return edge_point(data[contour_index].edges[anchor].curve, parameter);
    };
    const Point start = contour.closed && candidates[0]
        ? exit_point(0) : contour.anchors.front().position;
    const auto contour_begin = output.elements.size();
    output.elements.push_back({PathVerb::move, {{start, {}, {}}}});
    select_authored_anchor(output, path, contour.anchors.front().id, output.elements.size() - 1);
    include_point(start, bounds, first_bound);

    for (std::size_t edge = 0; edge < data[contour_index].edges.size(); ++edge) {
      const std::size_t target = contour.closed ? (edge + 1) % count : edge + 1;
      const double start_t = solved[edge] ? solved[edge]->outgoing_t : trims[edge].start;
      const double end_t = solved[target] ? solved[target]->incoming_t : trims[edge].end;
      const auto retained_begin = output.elements.size();
      if (const auto retained = cubic_subcurve(
              data[contour_index].edges[edge].curve, start_t, end_t)) {
        if (retained->straight) {
          output.elements.push_back({PathVerb::line, {{retained->p3, {}, {}}}});
          include_point(retained->p3, bounds, first_bound);
        } else {
          output.elements.push_back(
              {PathVerb::cubic, {{retained->p1, retained->p2, retained->p3}}});
          include_cubic_extrema(*retained, bounds, first_bound);
        }
      }
      select_authored_anchor(output, path, contour.anchors[target].id, retained_begin);
      if (!selection_owner.text().empty() && retained_begin < output.elements.size())
        output.selections.push_back({{selection_owner, "generated/original"},
                                     retained_begin, output.elements.size()});
      if (!candidates[target]) continue;
      const std::size_t incoming = (target + count - 1) % count;
      const auto& incoming_curve = data[contour_index].edges[incoming].curve;
      const auto& outgoing_curve = data[contour_index].edges[target].curve;
      const double incoming_t = solved[target] ? solved[target]->incoming_t
                                               : trims[incoming].end;
      const double outgoing_t = solved[target] ? solved[target]->outgoing_t
                                               : trims[target].start;
      const Point entry = edge_point(incoming_curve, incoming_t);
      const Point exit = edge_point(outgoing_curve, outgoing_t);
      const Point incoming_tangent = solved[target]
          ? solved[target]->incoming_tangent
          : tangent(incoming_curve, incoming_t).value_or(
                mul(candidates[target]->toward_previous, -1.0));
      const Point outgoing_tangent = solved[target]
          ? solved[target]->outgoing_tangent
          : tangent(outgoing_curve, outgoing_t).value_or(
                candidates[target]->toward_next);
      const double radius = *contour.anchors[target].corner_radius * scales[target];
      const double angle = 2.0 * std::atan(1.0 / candidates[target]->coefficient);
      const double handle = solved[target] ? solved[target]->handle
          : 4.0 / 3.0 * radius * std::tan((std::numbers::pi - angle) / 4.0);
      const Cubic arc{entry, add(entry, mul(incoming_tangent, handle)),
                      sub(exit, mul(outgoing_tangent, handle)), exit, false};
      output.elements.push_back({PathVerb::cubic, {{arc.p1, arc.p2, arc.p3}}});
      select_authored_anchor(output, path, contour.anchors[target].id, output.elements.size() - 1);
      if (!selection_owner.text().empty())
        output.selections.push_back({{selection_owner, "generated/corners"},
                                     output.elements.size() - 1, output.elements.size()});
      include_cubic_extrema(arc, bounds, first_bound);
    }
    if (contour.closed) {
      output.elements.push_back({PathVerb::close, {}});
      select_authored_anchor(output, path, contour.anchors.front().id, output.elements.size() - 1);
    }
    output.contour_sources.push_back({contour.id, contour_begin, output.elements.size()});
  }
  if (!first_bound) output.bounds = bounds;
  return output;
}

}  // namespace

std::optional<LiveCornerSelection> analyze_live_corners(
    const PathIntent& path, std::span<const Uuid> anchors, bool shared_limit) {
  const auto analysis = analyze(path, anchors);
  if (!analysis) return std::nullopt;
  const double maximum = shared_limit ? analysis->shared_maximum
      : std::ranges::max_element(analysis->individual_maximum,
          {}, [](const auto& entry) { return entry.second; })->second;
  if (!(maximum > 0.0) || !is_finite(maximum)) return std::nullopt;
  LiveCornerSelection result;
  result.maximum_radius = maximum;
  result.requested_radius = shared_limit ? analysis->shared_requested
                                         : analysis->individual_requested;
  for (const auto& candidate : analysis->candidates)
    result.anchors.push_back(candidate.anchor->id);
  return result;
}

namespace {

// Each corner is clamped to the same limit a uniform radius would use, so
// per-corner radii always fit their edges.
template <typename RadiusFor>
bool apply_corner_radii(PathIntent& path, std::span<const Uuid> anchors,
                        bool shared_limit, RadiusFor radius_for) {
  const auto analysis = analyze(path, anchors);
  if (!analysis || !(analysis->shared_maximum > 0.0)) return false;
  std::unordered_map<std::string, double> applied;
  for (const auto& candidate : analysis->candidates) {
    const double maximum = shared_limit ? analysis->shared_maximum
        : analysis->individual_maximum.at(candidate.anchor->id.text());
    const double radius = radius_for(*candidate.anchor);
    applied.emplace(candidate.anchor->id.text(),
                    is_finite(radius) ? std::clamp(radius, 0.0, maximum) : 0.0);
  }
  for (auto& contour : path.contours) for (auto& anchor : contour.anchors) {
    const auto found = applied.find(anchor.id.text());
    if (found == applied.end()) continue;
    if (found->second > 0.0) anchor.corner_radius = found->second;
    else anchor.corner_radius.reset();
  }
  return true;
}

}  // namespace

bool set_live_corner_radius(PathIntent& path, std::span<const Uuid> anchors,
                            double radius, bool shared_limit) {
  if (!is_finite(radius) || radius < 0.0) return false;
  return apply_corner_radii(path, anchors, shared_limit,
                            [radius](const PathAnchorIntent&) { return radius; });
}

CanonicalPath evaluate_live_path_corners(const PathIntent& path) {
  return evaluate_live(path);
}

CanonicalPath round_all_path_corners(const CanonicalPath& source, double radius,
                                     bool shared_limit, const Uuid& selection_owner,
                                     const std::function<double(Point, std::size_t element)>& radius_at,
                                     const std::function<bool(std::size_t element)>& held) {
  const auto retained = [&] {
    auto result = source;
    if (!selection_owner.text().empty()) select_path(result, selection_owner, "generated/original");
    return result;
  };
  if (!radius_at && (!is_finite(radius) || radius <= 0.0)) return retained();
  // Zero-length segments (a deformer's closing segment, a repeated point) would cap
  // their neighboring corners' radius at zero; corners are read without them.
  CanonicalPath corners;
  corners.fill_rule = source.fill_rule;
  corners.bounds = source.bounds;
  std::vector<std::size_t> origin;  // corners element -> source element
  {
    Point current{};
    const auto same = [](Point a, Point b) { return std::abs(a.x - b.x) <= 1e-9 && std::abs(a.y - b.y) <= 1e-9; };
    for (std::size_t index = 0; index < source.elements.size(); ++index) {
      const auto& element = source.elements[index];
      const int count = element.verb == PathVerb::cubic ? 3 : element.verb == PathVerb::quadratic ? 2
          : element.verb == PathVerb::close ? 0 : 1;
      if (element.verb != PathVerb::move && count &&
          std::all_of(element.points.begin(), element.points.begin() + count, [&](Point p) { return same(p, current); }))
        continue;
      if (count) current = element.points[static_cast<std::size_t>(count - 1)];
      corners.elements.push_back(element);
      origin.push_back(index);
    }
  }
  PathIntent path = editable_path_from_canonical(
      corners, make_uuid_v7(), "Rounding source", {}, std::nullopt, {});
  std::vector<Uuid> source_contours;
  for (std::size_t i = 0; i < source.elements.size(); ++i)
    if (source.elements[i].verb == PathVerb::move)
      source_contours.push_back(path_contour_source(source, i));
  std::vector<Uuid> anchors;
  for (const auto& contour : path.contours)
    for (const auto& anchor : contour.anchors) anchors.push_back(anchor.id);
  const auto selection = analyze_live_corners(path, anchors, shared_limit);
  if (!selection) return retained();
  // Anchors of each contour follow its endpoint elements in order.
  std::unordered_map<std::string, std::size_t> anchor_elements;
  {
    std::size_t contour = 0;
    for (std::size_t first = 0; first < corners.elements.size() && contour < path.contours.size();) {
      std::size_t end = first + 1;
      while (end < corners.elements.size() && corners.elements[end].verb != PathVerb::move) ++end;
      std::size_t anchor = 0;
      for (auto element = first; element < end && anchor < path.contours[contour].anchors.size(); ++element)
        if (corners.elements[element].verb != PathVerb::close)
          anchor_elements.emplace(path.contours[contour].anchors[anchor++].id.text(), origin[element]);
      ++contour;
      first = end;
    }
  }
  std::unordered_set<std::string> sharp;
  if (held)
    for (const auto& [anchor, element] : anchor_elements)
      if (held(element)) sharp.insert(anchor);
  const bool applied = radius_at || !sharp.empty()
      ? apply_corner_radii(path, selection->anchors, shared_limit,
            [&](const PathAnchorIntent& anchor) {
              if (sharp.contains(anchor.id.text())) return 0.0;
              if (!radius_at) return radius;
              const auto found = anchor_elements.find(anchor.id.text());
              return radius_at(anchor.position, found == anchor_elements.end() ? 0 : found->second);
            })
      : set_live_corner_radius(path, selection->anchors, radius, shared_limit);
  if (!applied) return retained();
  auto result = evaluate_live(path, selection_owner);
  result.fill_rule = source.fill_rule;
  // Upstream sets follow their corners, so a later modifier can still read them.
  for (const auto& anchor : result.point_anchors) {
    const auto found = anchor_elements.find(anchor.anchor.text());
    if (found == anchor_elements.end()) continue;
    for (const auto& span : source.selections) {
      if (found->second < span.first || found->second >= span.end) continue;
      auto& spans = result.selections;
      if (!spans.empty() && spans.back().selection == span.selection && spans.back().end == anchor.first)
        spans.back().end = anchor.end;
      else spans.push_back({span.selection, anchor.first, anchor.end});
    }
  }
  result.point_anchors.clear();  // Temporary reconstruction IDs are not source identities.
  for (auto& contour : result.contour_sources) {
    const auto found = std::ranges::find(path.contours, contour.contour, &PathContourIntent::id);
    const auto index = static_cast<std::size_t>(found - path.contours.begin());
    contour.contour = index < source_contours.size() ? source_contours[index] : Uuid{};
  }
  std::erase_if(result.contour_sources, [](const auto& source) { return source.contour.empty(); });
  return result;
}

}  // namespace vecto::core
