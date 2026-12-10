#include "generate_trim.hpp"
#include "generate_trim_internal.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "../evaluation/scalar_noise_evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace vecto::geometry {
namespace trim_detail {

using core::CanonicalPath;
using core::PathElement;
using core::PathVerb;
using core::Point;

constexpr std::array kGaussAbscissae{
    -0.9602898564975363, -0.7966664774136267, -0.525532409916329,
    -0.1834346424956498, 0.1834346424956498, 0.525532409916329,
    0.7966664774136267, 0.9602898564975363};
constexpr std::array kGaussWeights{
    0.1012285362903763, 0.2223810344533745, 0.3137066458778873,
    0.362683783378362, 0.362683783378362, 0.3137066458778873,
    0.2223810344533745, 0.1012285362903763};

using point_math::lerp;

std::pair<Cubic, Cubic> split_cubic(const Cubic& edge, double parameter) noexcept {
  const Point a = lerp(edge.start, edge.control1, parameter);
  const Point b = lerp(edge.control1, edge.control2, parameter);
  const Point c = lerp(edge.control2, edge.end, parameter);
  const Point d = lerp(a, b, parameter);
  const Point e = lerp(b, c, parameter);
  const Point point = lerp(d, e, parameter);
  return {{edge.start, a, d, point, 0.0},
          {point, e, c, edge.end, 0.0}};
}

double cubic_arc_length(const Cubic& edge, double end_parameter = 1.0) noexcept {
  if (end_parameter <= 0.0) return 0.0;
  const double half = end_parameter * 0.5;
  double sum{};
  for (std::size_t index = 0; index < kGaussAbscissae.size(); ++index) {
    const double parameter = half * (kGaussAbscissae[index] + 1.0);
    const double inverse = 1.0 - parameter;
    const double dx = 3.0 * inverse * inverse * (edge.control1.x - edge.start.x) +
        6.0 * inverse * parameter * (edge.control2.x - edge.control1.x) +
        3.0 * parameter * parameter * (edge.end.x - edge.control2.x);
    const double dy = 3.0 * inverse * inverse * (edge.control1.y - edge.start.y) +
        6.0 * inverse * parameter * (edge.control2.y - edge.control1.y) +
        3.0 * parameter * parameter * (edge.end.y - edge.control2.y);
    sum += kGaussWeights[index] * std::hypot(dx, dy);
  }
  return sum * half;
}

double cubic_parameter_at_length(const Cubic& edge, double target) noexcept {
  if (target <= 0.0 || edge.length <= kEpsilon) return 0.0;
  if (target >= edge.length) return 1.0;
  double lower{}, upper{1.0}, parameter = target / edge.length;
  for (int iteration = 0; iteration < 10; ++iteration) {
    const double measured = cubic_arc_length(edge, parameter);
    if (std::abs(measured - target) <= std::max(1.0e-9, edge.length * 1.0e-10))
      break;
    if (measured < target) lower = parameter;
    else upper = parameter;
    const double inverse = 1.0 - parameter;
    const double dx = 3.0 * inverse * inverse * (edge.control1.x - edge.start.x) +
        6.0 * inverse * parameter * (edge.control2.x - edge.control1.x) +
        3.0 * parameter * parameter * (edge.end.x - edge.control2.x);
    const double dy = 3.0 * inverse * inverse * (edge.control1.y - edge.start.y) +
        6.0 * inverse * parameter * (edge.control2.y - edge.control1.y) +
        3.0 * parameter * parameter * (edge.end.y - edge.control2.y);
    const double speed = std::hypot(dx, dy);
    const double candidate = speed > kEpsilon
        ? parameter - (measured - target) / speed
        : std::numeric_limits<double>::quiet_NaN();
    parameter = std::isfinite(candidate) && candidate > lower && candidate < upper
        ? candidate : (lower + upper) * 0.5;
  }
  return parameter;
}

std::optional<Cubic> subcurve(const Cubic& edge, double from, double to) noexcept {
  if (to - from <= kEpsilon) return std::nullopt;
  if (from <= kEpsilon && to >= 1.0 - kEpsilon) return edge;
  auto [prefix, ignored] = split_cubic(edge, to);
  (void)ignored;
  auto retained = from <= kEpsilon ? prefix : split_cubic(prefix, from / to).second;
  auto source = edge.source.value_or(core::CubicSourceSpan{});
  if (!edge.source) {
    source.derivative_controls = {{{edge.control1.x - edge.start.x, edge.control1.y - edge.start.y},
        {edge.control2.x - edge.control1.x, edge.control2.y - edge.control1.y},
        {edge.end.x - edge.control2.x, edge.end.y - edge.control2.y}}};
  }
  const double parameter_start = source.parameter_start, parameter_end = source.parameter_end;
  source.parameter_start = std::lerp(parameter_start, parameter_end, from <= kEpsilon ? 0.0 : from);
  source.parameter_end = std::lerp(parameter_start, parameter_end, to);
  source.fragment = {retained.start, retained.control1, retained.control2, retained.end};
  retained.source = source;
  return retained;
}

std::vector<Contour> contours_of(const CanonicalPath& path) {
  std::vector<Contour> result;
  Contour current{};
  bool has_current{};
  Point cursor{};
  const auto finish = [&] {
    if (has_current && !current.edges.empty()) result.push_back(std::move(current));
    current = {};
    has_current = false;
  };
  const auto append = [&](Point control1, Point control2, Point end,
                          const core::CubicSourceSpan* source = nullptr) {
    if (!has_current) return;
    Cubic edge{cursor, control1, control2, end, 0.0};
    if (source) edge.source = *source;
    edge.length = cubic_arc_length(edge);
    if (edge.length > kEpsilon) current.edges.push_back(edge);
    cursor = end;
  };
  for (std::size_t index = 0; index < path.elements.size(); ++index) {
    const auto& element = path.elements[index];
    switch (element.verb) {
      case PathVerb::move:
        finish();
        cursor = element.points[0];
        current = Contour{cursor, {}, false, path.fill_rule};
        current.source_contour = core::path_contour_source(path, index);
        has_current = true;
        break;
      case PathVerb::line:
        append(cursor, element.points[0], element.points[0]);
        break;
      case PathVerb::quadratic: {
        const Point control = element.points[0];
        const Point end = element.points[1];
        append(lerp(cursor, control, 2.0 / 3.0),
               lerp(end, control, 2.0 / 3.0), end);
        break;
      }
      case PathVerb::cubic:
        append(element.points[0], element.points[1], element.points[2],
               core::cubic_source_span(path, index));
        break;
      case PathVerb::close:
        if (has_current) {
          if (std::hypot(cursor.x - current.start.x,
                         cursor.y - current.start.y) > kEpsilon)
            append(cursor, current.start, current.start);
          current.closed = true;
        }
        finish();
        break;
    }
  }
  finish();
  return result;
}

std::optional<CanonicalPath> retained_path(const Contour& contour,
                                           double start_parameter,
                                           double end_parameter) {
  const double span = end_parameter - start_parameter;
  if (span <= kEpsilon) return std::nullopt;
  double total{};
  for (const auto& edge : contour.edges) total += edge.length;
  if (total <= kEpsilon) return std::nullopt;

  const double normalized_start = contour.closed
      ? std::fmod(std::fmod(start_parameter, 1.0) + 1.0, 1.0)
      : std::clamp(start_parameter, 0.0, 1.0);
  const double normalized_end = contour.closed
      ? normalized_start + std::min(1.0, span)
      : std::clamp(end_parameter, normalized_start, 1.0);
  if (normalized_end - normalized_start <= kEpsilon) return std::nullopt;

  const double start_distance = normalized_start * total;
  const double end_distance = normalized_end * total;
  std::vector<Cubic> retained;
  const int passes = contour.closed && end_distance > total + kEpsilon ? 2 : 1;
  double traveled{};
  for (int pass = 0; pass < passes; ++pass) {
    for (const auto& edge : contour.edges) {
      const double edge_start = traveled;
      const double edge_end = traveled + edge.length;
      const double from_distance = std::max(start_distance, edge_start);
      const double to_distance = std::min(end_distance, edge_end);
      if (to_distance - from_distance > kEpsilon) {
        const double from = cubic_parameter_at_length(edge, from_distance - edge_start);
        const double to = cubic_parameter_at_length(edge, to_distance - edge_start);
        if (auto piece = subcurve(edge, from, to)) retained.push_back(*piece);
      }
      traveled = edge_end;
    }
  }
  if (retained.empty()) return std::nullopt;

  CanonicalPath output;
  output.fill_rule = contour.fill_rule;
  output.elements.push_back({PathVerb::move, {{retained.front().start, {}, {}}}});
  for (const auto& edge : retained) {
    if (edge.source) {
      auto source = *edge.source;
      source.element = output.elements.size();
      output.cubic_sources.push_back(source);
    }
    output.elements.push_back({PathVerb::cubic,
                               {{edge.control1, edge.control2, edge.end}}});
  }
  if (!contour.source_contour.empty())
    output.contour_sources.push_back({contour.source_contour, 0, output.elements.size()});
  update_bounds(output);
  return output;
}

}  // namespace trim_detail

GenerateResult evaluate_trim(const std::vector<core::CanonicalPath>& input,
                             const core::GenerateModifierIntent& intent,
                             std::size_t max_output_segments,
                             const GenerateEvaluationContext& context) {
  using namespace trim_detail;
  GenerateResult result;
  std::vector<IndexedContour> contours;
  double total_length{};
  std::uint32_t field_offset{};
  for (std::size_t source_index = 0; source_index < input.size(); ++source_index) {
    if (intent.trim.connected_network) {
      append_trim_networks(input[source_index], source_index, field_offset, total_length, contours, result);
      field_offset += static_cast<std::uint32_t>(std::ranges::count_if(input[source_index].elements,
          [](const auto& element) { return element.verb == PathVerb::move; }));
      continue;
    }
    auto path_contours = contours_of(input[source_index]);
    for (auto& contour : path_contours) {
      double length{};
      for (const auto& edge : contour.edges) length += edge.length;
      contours.push_back({std::move(contour),
                          static_cast<std::uint32_t>(contours.size()),
                          source_index, length, total_length,
                          static_cast<std::uint32_t>(contours.size()), {}, {}, {}});
      total_length += length;
    }
  }
  const auto count = static_cast<std::uint32_t>(contours.size());
  // Network passthroughs come first; every (repetition, contour) pair then
  // owns one slot whether or not its trimmed range survives.
  const auto passthroughs = static_cast<std::uint32_t>(result.paths.size());
  for (std::uint32_t slot = 0; slot < passthroughs; ++slot) result.paths[slot].member_slot = slot;
  result.member_slots = passthroughs;
  result.valid_empty = !contours.empty() || !result.paths.empty();
  auto repeat = intent.trim;
  if (!core::valid_trim_intent(repeat)) return result;
  const auto field_value = [&](std::string_view property, double base, Point point,
      std::uint32_t contour, std::uint32_t repetition, std::uint32_t population,
      double low, double high) {
    if (!context.trim_value) return base;
    const double value = context.trim_value(property, base, point, contour, repetition, population);
    return std::isfinite(value) ? std::clamp(value, low, high) : base;
  };
  const Point anchor = contours.empty() ? Point{} : contours.front().contour.start;
  const auto anchor_index = contours.empty() ? 0 : contours.front().field_index;
  repeat.iterations = static_cast<std::uint32_t>(std::round(field_value(
      "trim.iterations", repeat.iterations, anchor, anchor_index, 0, 1, 1, 1000)));
  const bool distance = repeat.units == core::TrimUnits::distance;
  const bool sequential = std::round(field_value(core::kTrimDistribution,
      static_cast<double>(intent.distribution), anchor, anchor_index, 0, 1, 0, 1)) == 1;
  // Arc-length tables and repetition-invariant fields are shared by every copy.
  std::vector<TrimRangeParameters> ranges;
  for (const auto& indexed : contours) {
    const double domain = std::max(kEpsilon, sequential ? total_length : indexed.length);
    TrimRangeParameters parameters = distance
        ? TrimRangeParameters{repeat.distance_start / domain, repeat.distance_end / domain,
                              repeat.distance_offset / domain,
                              std::abs(repeat.distance_end - repeat.distance_start) / domain}
        : TrimRangeParameters{intent.start, intent.end, intent.range_offset};
    if (context.trim_parameters && !context.trim_fields_per_repetition)
      parameters = context.trim_parameters(indexed.contour.start, indexed.field_index, 0, 1, parameters);
    ranges.push_back(parameters);
  }
  const auto sample = [](const auto& profile, double x, double maximum) {
    return std::clamp(core::evaluate_spline_profile(profile, x).value_or(1.0), 0.0, maximum);
  };
  struct IterationSample final {
    std::uint32_t trims{};
    double length_scale{}, speed_scale{};
  };
  std::vector<IterationSample> iterations;
  iterations.reserve(repeat.iterations);
  std::uint32_t repetitions{};
  for (std::uint32_t iteration = 0; iteration < repeat.iterations; ++iteration) {
    const double x = repeat.iterations > 1 ? double(iteration) / (repeat.iterations - 1) : 0.0;
    IterationSample value{
        static_cast<std::uint32_t>(std::round(field_value(core::kTrimCountField,
            sample(repeat.count_profile, x, core::kMaximumTrimsPerIteration), anchor, anchor_index,
            repeat.reverse ? repeat.iterations - 1 - iteration : iteration,
            repeat.iterations, 0, core::kMaximumTrimsPerIteration))),
        sample(repeat.length_profile, x, 1.0), sample(repeat.speed_profile, x, 1.0)};
    if (value.length_scale <= kEpsilon && !context.trim_value) value.trims = 0;
    repetitions += value.trims;
    iterations.push_back(value);
  }
  const auto hash = [](std::uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
  };
  std::size_t used{}, work{}, network_work{};
  const auto overflow = [&] {
    result.paths.clear(); result.overflow = true; result.valid_empty = false;
    return result;
  };
  const auto segment_count = [](const CanonicalPath& path) {
    return static_cast<std::size_t>(std::ranges::count_if(path.elements,
        [](const auto& element) { return element.verb != PathVerb::move; }));
  };
  for (const auto& path : result.paths) used += segment_count(path.path);
  if (used > max_output_segments) return overflow();
  std::uint32_t repetition{};
  for (std::uint32_t iteration = 0; iteration < repeat.iterations; ++iteration) {
    const auto [trims, length_scale, speed_scale] = iterations[iteration];
    for (std::uint32_t trim = 0; trim < trims; ++trim, ++repetition) for (const auto& indexed : contours) {
      if (++work > max_output_segments) return overflow();
      if (indexed.length <= kEpsilon) continue;
      const auto scalar = [&](std::string_view property, double base, double low, double high) {
        return field_value(property, base, indexed.contour.start, indexed.field_index,
            repeat.reverse ? repetitions - 1 - repetition : repetition, repetitions, low, high);
      };
      const auto seed = static_cast<std::uint32_t>(std::round(scalar("trim.seed", repeat.seed, 0, 4294967295.0)));
      const auto random = [&](std::uint64_t channel) {
        const auto bits = hash(hash(seed) ^ hash(iteration + 0x10000ULL) ^
            hash(trim + 0x20000ULL) ^ hash(indexed.index + 0x30000ULL) ^ hash(channel));
        return double(bits >> 11) * (2.0 / 9007199254740992.0) - 1.0;
      };
      auto parameters = ranges[indexed.index];
      if (context.trim_parameters && context.trim_fields_per_repetition)
        parameters = context.trim_parameters(indexed.contour.start, indexed.field_index,
            repeat.reverse ? repetitions - 1 - repetition : repetition, repetitions, parameters);
      const double domain = sequential && distance ? total_length : indexed.length;
      const double variation = parameters.field_extent / 100.0;
      double start = parameters.start + random(1) * scalar("trim.start_variation", repeat.start_variation, 0, 100) * variation;
      double end = parameters.end + random(2) * scalar("trim.end_variation", repeat.end_variation, 0, 100) * variation;
      parameters.offset += random(3) * scalar("trim.offset_variation", repeat.offset_variation, 0, 100) * variation;
      const double speed = scalar("trim.speed", distance ? repeat.distance_speed : repeat.speed, -1e6, 1e6) /
                           (distance ? domain : 100.0);
      parameters.offset += context.time_seconds * speed * scalar(core::kTrimSpeedScaleField, speed_scale, 0, 1) *
          (1.0 + random(4) * scalar("trim.speed_variation", repeat.speed_variation, 0, 100) / 100.0);
      if (sequential) {
        const double scale = distance ? total_length / indexed.length : count;
        const double origin = distance ? indexed.preceding_length / indexed.length : indexed.index;
        start = std::clamp(start * scale - origin, 0.0, 1.0);
        end = std::clamp(end * scale - origin, 0.0, 1.0);
        if (distance) parameters.offset *= scale;
        if (end - start <= kEpsilon) continue;
      }
      const double span = (indexed.contour.closed && end < start ? 1.0 - start + end : end - start) *
                         scalar(core::kTrimLengthField, length_scale, 0, 1);
      const double offset_start = start + parameters.offset;
      auto retained = indexed.network
          ? retained_network(indexed, input[indexed.source_index], std::clamp(offset_start, 0.0, 1.0),
                             std::clamp(offset_start + span, 0.0, 1.0), network_work, result.overflow)
          : indexed.contour.closed
          ? retained_path(indexed.contour, offset_start, offset_start + std::clamp(span, 0.0, 1.0))
          : retained_path(indexed.contour, std::clamp(offset_start, 0.0, 1.0),
                          std::clamp(offset_start + span, 0.0, 1.0));
      if (result.overflow) {
        result.warning = "Connected Network Trim exceeded its work budget; source is shown";
        return overflow();
      }
      if (!retained) continue;
      const std::size_t segments = segment_count(*retained);
      if (segments > max_output_segments - used) return overflow();
      used += segments;
      result.paths.push_back({std::move(*retained), GenerateRole::primary, indexed.source_index});
      result.paths.back().member_slot = passthroughs + repetition * count + indexed.index;
    }
  }
  result.member_slots = passthroughs + repetitions * count;
  if (repeat.reverse) {
    std::ranges::reverse(result.paths);
    for (auto& path : result.paths) *path.member_slot = result.member_slots - 1 - *path.member_slot;
  }
  return result;
}

}  // namespace vecto::geometry
