#include "curl.hpp"
#include "vecto/core/point_population.hpp"
#include "curl_internal.hpp"
#include "curl_fitting.hpp"
#include "curl_network.hpp"
#include "deformer_field_parameters.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <ranges>
#include <vector>

namespace vecto::core {
namespace curl_detail {

Point mix(Point left, Point right, double amount) noexcept {
  return geometry::point_math::lerp(left, right, amount);
}
std::optional<Point> unit(Point vector) noexcept {
  const double magnitude = std::hypot(vector.x, vector.y);
  if (!(magnitude > kEpsilon) || !is_finite(magnitude)) return std::nullopt;
  return mul(vector, 1.0 / magnitude);
}

CubicSegment line_segment(Point start, Point end) noexcept {
  return {start, end, end};
}

std::vector<Contour> parse_contours(const CanonicalPath& path) {
  std::vector<Contour> contours;
  Contour current;
  Point cursor{};
  bool active = false;
  const auto finish = [&] {
    if (active && !current.original.empty()) contours.push_back(std::move(current));
    current = {};
    active = false;
  };
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::move) {
      finish();
      current.start = element.points[0];
      cursor = current.start;
      current.original.push_back(element);
      active = true;
    } else if (element.verb == PathVerb::line && active) {
      current.segments.push_back(line_segment(cursor, element.points[0]));
      cursor = element.points[0];
      current.original.push_back(element);
    } else if (element.verb == PathVerb::quadratic && active) {
      const Point control = element.points[0];
      const Point end = element.points[1];
      current.segments.push_back({mix(cursor, control, 2.0 / 3.0),
                                  mix(end, control, 2.0 / 3.0), end});
      cursor = end;
      current.original.push_back(element);
    } else if (element.verb == PathVerb::cubic && active) {
      current.segments.push_back(
          {element.points[0], element.points[1], element.points[2]});
      cursor = element.points[2];
      current.original.push_back(element);
    } else if (element.verb == PathVerb::close && active) {
      current.closed = true;
      current.original.push_back(element);
      finish();
    }
  }
  finish();
  return contours;
}

double cubic_arc_length(Point start, const CubicSegment& segment,
                        double end_parameter) noexcept {
  if (end_parameter <= 0.0) return 0.0;
  const double half = end_parameter * 0.5;
  double sum = 0.0;
  for (std::size_t index = 0; index < kGaussAbscissae.size(); ++index) {
    const double t = half * (kGaussAbscissae[index] + 1.0);
    const double u = 1.0 - t;
    const double dx = 3.0 * u * u * (segment.control1.x - start.x) +
        6.0 * u * t * (segment.control2.x - segment.control1.x) +
        3.0 * t * t * (segment.end.x - segment.control2.x);
    const double dy = 3.0 * u * u * (segment.control1.y - start.y) +
        6.0 * u * t * (segment.control2.y - segment.control1.y) +
        3.0 * t * t * (segment.end.y - segment.control2.y);
    sum += kGaussWeights[index] * std::hypot(dx, dy);
  }
  return sum * half;
}

double parameter_at_length(Point start, const CubicSegment& segment,
                           double target, double total) noexcept {
  if (target <= 0.0 || total <= kEpsilon) return 0.0;
  if (target >= total) return 1.0;
  double lower = 0.0, upper = 1.0, parameter = target / total;
  for (int iteration = 0; iteration < 12; ++iteration) {
    const double measured = cubic_arc_length(start, segment, parameter);
    if (std::abs(measured - target) <= std::max(1.0e-9, total * 1.0e-10)) break;
    if (measured < target) lower = parameter; else upper = parameter;
    const double u = 1.0 - parameter;
    const double dx = 3.0 * u * u * (segment.control1.x - start.x) +
        6.0 * u * parameter * (segment.control2.x - segment.control1.x) +
        3.0 * parameter * parameter * (segment.end.x - segment.control2.x);
    const double dy = 3.0 * u * u * (segment.control1.y - start.y) +
        6.0 * u * parameter * (segment.control2.y - segment.control1.y) +
        3.0 * parameter * parameter * (segment.end.y - segment.control2.y);
    const double speed = std::hypot(dx, dy);
    const double next = speed > kEpsilon ? parameter - (measured - target) / speed
                                         : std::numeric_limits<double>::quiet_NaN();
    parameter = is_finite(next) && next > lower && next < upper
        ? next : (lower + upper) * 0.5;
  }
  return parameter;
}

std::pair<CubicSegment, CubicSegment> split_cubic(
    Point start, const CubicSegment& segment, double parameter) noexcept {
  const Point a = mix(start, segment.control1, parameter);
  const Point b = mix(segment.control1, segment.control2, parameter);
  const Point c = mix(segment.control2, segment.end, parameter);
  const Point d = mix(a, b, parameter);
  const Point e = mix(b, c, parameter);
  const Point point = mix(d, e, parameter);
  return {{a, d, point}, {e, c, segment.end}};
}

std::optional<Piece> subcurve(Point start, const CubicSegment& segment,
                              double from, double to) noexcept {
  if (to - from <= kEpsilon) return std::nullopt;
  if (from <= kEpsilon && to >= 1.0 - kEpsilon)
    return Piece{start, {segment}};
  const auto [prefix, unused] = split_cubic(start, segment, to);
  (void)unused;
  if (from <= kEpsilon) return Piece{start, {prefix}};
  const auto [discarded, suffix] = split_cubic(start, prefix, from / to);
  return Piece{discarded.end, {suffix}};
}

Metric contour_metric(const Contour& contour) noexcept {
  Metric metric;
  metric.lengths.reserve(contour.segments.size());
  Point start = contour.start;
  for (const auto& segment : contour.segments) {
    const double length = cubic_arc_length(start, segment);
    metric.lengths.push_back(length);
    metric.total += length;
    start = segment.end;
  }
  return metric;
}

double contour_amount(const Contour& contour, const Metric& metric, const BendIntent& intent,
                      const BendEvaluationContext& context, const CanonicalPath* input,
                      std::size_t source_element) {
  if (!context.parameter_value) return intent.curl_amount;
  double remaining = metric.total * 0.5;
  Point start = contour.start;
  for (std::size_t i = 0; i < contour.segments.size(); ++i) {
    const auto& segment = contour.segments[i];
    if (remaining <= metric.lengths[i] || i + 1 == contour.segments.size()) {
      const double t = parameter_at_length(start, segment, remaining, metric.lengths[i]);
      return std::clamp(deformer_parameter_field_value(context, kCurlAmount, intent.curl_amount, 0.0,
          cubic_point(start, segment, t), input, source_element + i, source_element + i + 1, t), -1.0, 1.0);
    }
    remaining -= metric.lengths[i];
    start = segment.end;
  }
  return intent.curl_amount;
}

std::optional<Piece> trim_contour(const Contour& contour, const Metric& metric,
                                  double from, double to) {
  if (to - from <= kEpsilon || metric.total <= kEpsilon) return std::nullopt;
  const double start_distance = std::clamp(from, 0.0, 1.0) * metric.total;
  const double end_distance = std::clamp(to, 0.0, 1.0) * metric.total;
  Piece output;
  bool started = false;
  Point edge_start = contour.start;
  double traveled = 0.0;
  for (std::size_t index = 0; index < contour.segments.size(); ++index) {
    const auto& segment = contour.segments[index];
    const double edge_length = metric.lengths[index];
    const double edge_end = traveled + edge_length;
    const double retained_start = std::max(start_distance, traveled);
    const double retained_end = std::min(end_distance, edge_end);
    if (retained_end - retained_start > kEpsilon && edge_length > kEpsilon) {
      const double first = parameter_at_length(
          edge_start, segment, retained_start - traveled, edge_length);
      const double last = parameter_at_length(
          edge_start, segment, retained_end - traveled, edge_length);
      if (auto retained = subcurve(edge_start, segment, first, last)) {
        if (!started) { output.start = retained->start; started = true; }
        output.segments.insert(output.segments.end(), retained->segments.begin(),
                               retained->segments.end());
      }
    }
    traveled = edge_end;
    edge_start = segment.end;
  }
  return started && !output.segments.empty() ? std::optional{std::move(output)}
                                              : std::nullopt;
}

std::optional<Point> start_tangent(const Piece& piece) noexcept {
  if (piece.segments.empty()) return std::nullopt;
  const auto& segment = piece.segments.front();
  if (auto tangent = unit(sub(segment.control1, piece.start))) return tangent;
  if (auto tangent = unit(sub(segment.control2, piece.start))) return tangent;
  return unit(sub(segment.end, piece.start));
}

std::optional<Point> end_tangent(const Piece& piece) noexcept {
  if (piece.segments.empty()) return std::nullopt;
  Point start = piece.start;
  for (std::size_t index = 1; index < piece.segments.size(); ++index)
    start = piece.segments[index - 1].end;
  const auto& segment = piece.segments.back();
  if (auto tangent = unit(sub(segment.end, segment.control2))) return tangent;
  if (auto tangent = unit(sub(segment.end, segment.control1))) return tangent;
  return unit(sub(segment.end, start));
}

Piece reverse_piece(const Piece& source) {
  std::vector<Point> starts{source.start};
  for (const auto& segment : source.segments) starts.push_back(segment.end);
  Piece output;
  output.start = starts.back();
  output.segments.reserve(source.segments.size());
  for (std::size_t index = source.segments.size(); index-- > 0;) {
    const auto& segment = source.segments[index];
    output.segments.push_back(
        {segment.control2, segment.control1, starts[index]});
  }
  return output;
}

double curl_heading(double total_turn, double coil, double parameter) noexcept {
  const double tightening = std::clamp(coil, 0.0, 1.0) * 8.0;
  return total_turn * (parameter + tightening * parameter * parameter) /
      (1.0 + tightening);
}

Point integrated_interval(Point direction, double length, double total_turn,
                          double coil, double start, double end) noexcept {
  const double half = (end - start) * 0.5;
  const double center = (start + end) * 0.5;
  double local_x = 0.0, local_y = 0.0;
  for (std::size_t index = 0; index < kGaussAbscissae.size(); ++index) {
    const double parameter = center + half * kGaussAbscissae[index];
    const double heading = curl_heading(total_turn, coil, parameter);
    local_x += kGaussWeights[index] * std::cos(heading);
    local_y += kGaussWeights[index] * std::sin(heading);
  }
  local_x *= length * half;
  local_y *= length * half;
  const Point normal{-direction.y, direction.x};
  return add(mul(direction, local_x), mul(normal, local_y));
}

std::optional<Piece> generated_tail(Point boundary, Point forward_tangent,
                                    double length, double total_length,
                                    double coil, double amount, bool flip, bool start_side) {
  if (length <= kEpsilon || total_length <= kEpsilon) return std::nullopt;
  const Point direction = start_side ? mul(forward_tangent, -1.0) : forward_tangent;
  // Matches C:\Vecto: a complete source rolls twice, and the exposed tail
  // length controls the amount unrolled from the retained middle.
  const double total_turn = 4.0 * std::numbers::pi * length / total_length *
      amount * (flip ? -1.0 : 1.0);
  const std::size_t segment_count = std::clamp<std::size_t>(
      static_cast<std::size_t>(std::ceil(std::abs(total_turn) /
                                        (std::numbers::pi / 8.0))), 1, 256);
  std::vector<Point> points{boundary};
  points.reserve(segment_count + 1);
  for (std::size_t index = 0; index < segment_count; ++index) {
    const Point offset = integrated_interval(
        direction, length, total_turn, coil,
        static_cast<double>(index) / segment_count,
        static_cast<double>(index + 1) / segment_count);
    points.push_back(add(points.back(), offset));
  }
  Piece outward;
  outward.start = boundary;
  outward.segments.reserve(segment_count);
  const double step_length = length / segment_count;
  for (std::size_t index = 0; index < segment_count; ++index) {
    const double first = static_cast<double>(index) / segment_count;
    const double second = static_cast<double>(index + 1) / segment_count;
    const double angle1 = curl_heading(total_turn, coil, first);
    const double angle2 = curl_heading(total_turn, coil, second);
    const Point tangent1{direction.x * std::cos(angle1) - direction.y * std::sin(angle1),
                         direction.y * std::cos(angle1) + direction.x * std::sin(angle1)};
    const Point tangent2{direction.x * std::cos(angle2) - direction.y * std::sin(angle2),
                         direction.y * std::cos(angle2) + direction.x * std::sin(angle2)};
    outward.segments.push_back({
        add(points[index], mul(tangent1, step_length / 3.0)),
        sub(points[index + 1], mul(tangent2, step_length / 3.0)),
        points[index + 1]});
  }
  return start_side ? std::optional{reverse_piece(outward)}
                    : std::optional{std::move(outward)};
}

struct PartialTailMap final {
  Point start, direction;
  CubicSegment source;
  double distance{}, length{}, turn{}, coil{}, strength{};
  CurlBudget& budget;
  Point derivative(double t) const noexcept {
    if (!budget.sample()) return {};
    const double u = 1.0 - t;
    const auto tangent = add(add(mul(sub(source.control1, start), 3 * u * u),
                                 mul(sub(source.control2, source.control1), 6 * u * t)),
                            mul(sub(source.end, source.control2), 3 * t * t));
    const double angle = curl_heading(turn, coil, (distance + cubic_arc_length(start, source, t)) / length);
    const double c = std::cos(angle), s = std::sin(angle);
    const Point rolled{direction.x * c - direction.y * s, direction.x * s + direction.y * c};
    return mix(tangent, mul(rolled, std::hypot(tangent.x, tangent.y)), strength);
  }
  Point integral(double from, double to) const noexcept {
    if (!budget.sample()) return {};
    const auto original = sub(cubic_point(start, source, to), cubic_point(start, source, from));
    const auto rolled = integrated_interval(direction, length, turn, coil,
        (distance + cubic_arc_length(start, source, from)) / length,
        (distance + cubic_arc_length(start, source, to)) / length);
    return mix(original, rolled, strength);
  }
};

std::optional<Piece> amount_tail(const std::optional<Piece>& source, Point tangent,
    double length, double total_length, double coil, double amount, bool flip,
    bool start_side, CurlBudget& budget) {
  if (!source || amount == 0.0) return source;
  const Point boundary = start_side ? source->segments.back().end : source->start;
  if (std::abs(amount) == 1.0)
    return generated_tail(boundary, tangent, length, total_length, coil, amount, flip, start_side);
  const auto outward = start_side ? reverse_piece(*source) : *source;
  Piece output{boundary, {}};
  Point start = outward.start;
  double distance = 0.0;
  // Scale the actual turn with its sign, while smoothly retaining source curvature
  // near zero. This avoids snapping curved sources to a straight boundary tangent.
  for (const auto& segment : outward.segments) {
    const PartialTailMap map{start, start_side ? mul(tangent, -1.0) : tangent, segment,
        distance, length, 4.0 * std::numbers::pi * length / total_length * amount * (flip ? -1 : 1),
        coil, std::abs(amount), budget};
    if (!append_curl_interval(map, 0.0, 1.0,
        output.segments.empty() ? boundary : output.segments.back().end, output)) {
      budget.exhausted = true; return std::nullopt;
    }
    distance += cubic_arc_length(start, segment);
    start = segment.end;
  }
  return start_side ? reverse_piece(output) : output;
}

void append_original(CanonicalPath& path, const Contour& contour,
                     Rect& bounds, bool& first) {
  path.elements.insert(path.elements.end(), contour.original.begin(),
                       contour.original.end());
  for (const auto& element : contour.original) {
    const int count = element.verb == PathVerb::cubic ? 3 :
        element.verb == PathVerb::quadratic ? 2 :
        (element.verb == PathVerb::move || element.verb == PathVerb::line ? 1 : 0);
    for (int index = 0; index < count; ++index)
      include_point(bounds, first, element.points[index]);
  }
}

bool append_pieces(CanonicalPath& path,
                   const std::array<std::optional<Piece>, 3>& pieces,
                   Rect& bounds, bool& first, std::size_t& segment_count) {
  const auto available = std::ranges::find_if(pieces, [](const auto& piece) {
    return piece && !piece->segments.empty();
  });
  if (available == pieces.end()) return false;
  path.elements.push_back({PathVerb::move, {{(*available)->start, {}, {}}}});
  include_point(bounds, first, (*available)->start);
  for (const auto& piece : pieces) {
    if (!piece) continue;
    for (const auto& segment : piece->segments) {
      if (++segment_count > kMaximumSegments) return false;
      path.elements.push_back({PathVerb::cubic,
                               {{segment.control1, segment.control2, segment.end}}});
      include_point(bounds, first, segment.control1);
      include_point(bounds, first, segment.control2);
      include_point(bounds, first, segment.end);
    }
  }
  return true;
}

}  // namespace curl_detail

namespace {
// A fresh result rather than the moved local: GCC 14 reports a false array-bounds
// overflow when the warning string is moved out of a named result here.
BendEvaluationResult passed_through(const std::shared_ptr<const CanonicalPath>& input, std::string warning) {
  BendEvaluationResult result{input, std::move(warning)};
  result.passthrough = true;
  return result;
}
}  // namespace

BendEvaluationResult evaluate_curl_path(
    const std::shared_ptr<const CanonicalPath>& input, const BendIntent& intent,
    const BendEvaluationContext& context) {
  using namespace curl_detail;
  if (intent.curl_connected_network) return evaluate_curl_network(input, intent, context);
  BendEvaluationResult result;
  result.path = input;
  if (!input) { result.passthrough = true; return result; }
  const auto contours = parse_contours(*input);
  const std::size_t open_count = static_cast<std::size_t>(std::ranges::count_if(
      contours, [](const Contour& contour) { return !contour.closed; }));
  if (open_count == 0 || (!intent.curl_start && !intent.curl_end)) return result;

  auto output = std::make_shared<CanonicalPath>();
  output->fill_rule = input->fill_rule;
  Rect bounds;
  bool first = true, changed = false;
  std::size_t output_segments = 0, open_index = 0;
  std::size_t source_element = 0;
  CurlBudget budget;
  auto sampled = intent;
  for (const auto& contour : contours) {
    const auto contour_element = source_element;
    source_element += contour.original.size();
    if (contour.closed || contour.segments.empty()) {
      append_original(*output, contour, bounds, first);
      continue;
    }
    // Range and coil describe an entire tail, so sample once at its source
    // contour anchor, preserving exact component and input-member identity.
    apply_deformer_parameter_fields(sampled, intent, context, contour.start,
                                    input.get(), contour_element, contour_element);
    double start = sampled.start;
    double end = sampled.end;
    if (intent.curl_distribution == RangeDistribution::sequential) {
      start = std::clamp(start * open_count - open_index, 0.0, 1.0);
      end = std::clamp(end * open_count - open_index, 0.0, 1.0);
    }
    ++open_index;
    start = std::clamp(start + sampled.curl_offset, 0.0, 1.0);
    end = std::clamp(end + sampled.curl_offset, 0.0, 1.0);
    if (end - start <= kEpsilon ||
        (start <= kEpsilon && end >= 1.0 - kEpsilon)) {
      append_original(*output, contour, bounds, first);
      continue;
    }

    const Metric metric = contour_metric(contour);
    const double amount = contour_amount(contour, metric, intent, context, input.get(), contour_element);
    if (amount == 0.0) {
      append_original(*output, contour, bounds, first);
      continue;
    }
    const auto middle = trim_contour(contour, metric, start, end);
    if (!middle) {
      append_original(*output, contour, bounds, first);
      continue;
    }
    const auto first_tangent = start_tangent(*middle);
    const auto last_tangent = end_tangent(*middle);
    if (!first_tangent || !last_tangent) {
      append_original(*output, contour, bounds, first);
      continue;
    }
    const auto start_source = trim_contour(contour, metric, 0.0, start);
    const auto end_source = trim_contour(contour, metric, end, 1.0);
    const auto start_tail = intent.curl_start
        ? amount_tail(start_source, *first_tangent, metric.total * start,
                      metric.total, sampled.curl_coil, amount,
                      intent.curl_start_flip, true, budget)
        : start_source;
    const auto end_tail = intent.curl_end
        ? amount_tail(end_source, *last_tangent, metric.total * (1.0 - end),
                      metric.total, sampled.curl_coil, amount,
                      intent.curl_end_flip, false, budget)
        : end_source;
    if (budget.exhausted) {
      return passed_through(input, "Curl could not meet its 0.01-unit tolerance within the work/segment budget; input is passed through");
    }
    if (!append_pieces(*output, {start_tail, middle, end_tail}, bounds, first,
                       output_segments)) {
      return passed_through(input, "Curl exceeded its 100000 segment safety budget; input is passed through");
    }
    changed = true;
  }
  if (!changed) return result;
  output->bounds = first ? Rect{} : bounds;
  result.path = std::move(output);
  result.subdivided_segments = output_segments;
  return result;
}

}  // namespace vecto::core
