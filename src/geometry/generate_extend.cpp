#include "generate_extend.hpp"
#include "point_math.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/geometry/path_reverse.hpp"
#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::ExtendCurveMode;
using core::PathElement;
using core::PathVerb;
using core::Point;
using Cubic = std::array<Point, 4>;
constexpr double kEpsilon = 1.0e-10;

using point_math::add;
using point_math::dot;
using point_math::length;
using point_math::lerp;
using point_math::mul;
using point_math::sub;
Point unit(Point a) { const double l = length(a); return l > kEpsilon ? mul(a, 1 / l) : Point{}; }

Point endpoint(const PathElement& e) {
  return e.points[e.verb == PathVerb::cubic ? 2 : e.verb == PathVerb::quadratic ? 1 : 0];
}

Cubic cubic(Point start, const PathElement& e) {
  const Point end = endpoint(e);
  if (e.verb == PathVerb::cubic) return {start, e.points[0], e.points[1], end};
  if (e.verb == PathVerb::quadratic)
    return {start, lerp(start, e.points[0], 2.0 / 3), lerp(end, e.points[0], 2.0 / 3), end};
  return {start, lerp(start, end, 1.0 / 3), lerp(start, end, 2.0 / 3), end};
}

CanonicalPath cubic_path(const Cubic& p) {
  CanonicalPath result;
  result.elements = {{PathVerb::move, {{p[0], {}, {}}}},
                     {PathVerb::cubic, {{p[1], p[2], p[3]}}}};
  return result;
}

CanonicalPath line_path(Point start, Point tangent, double distance) {
  CanonicalPath result;
  result.elements = {{PathVerb::move, {{start, {}, {}}}},
                     {PathVerb::line, {{add(start, mul(tangent, distance)), {}, {}}}}};
  return result;
}

// Return the first useful endpoint segment, oriented from the endpoint inward.
std::optional<Cubic> terminal(const CanonicalPath& path, bool start) {
  std::optional<Cubic> result;
  Point cursor = path.elements.front().points[0];
  for (std::size_t i = 1; i < path.elements.size(); ++i) {
    auto p = cubic(cursor, path.elements[i]);
    cursor = p[3];
    if (length(sub(p[1], p[0])) + length(sub(p[2], p[0])) +
        length(sub(p[3], p[0])) <= kEpsilon) continue;
    if (const auto* source = core::cubic_source_span(path, i)) {
      // Express the same polynomial at this endpoint in its unsplit parameter
      // scale. Tiny Trim fragments cannot reliably encode its second/third
      // derivatives in their rounded control-point differences alone.
      const auto& d = source->derivative_controls;
      const double t = start ? source->parameter_start : source->parameter_end;
      Point a = lerp(lerp(d[0], d[1], t), lerp(d[1], d[2], t), t);
      const Point b = lerp(sub(d[1], d[0]), sub(d[2], d[1]), t);
      Point c = sub(sub(d[2], d[1]), sub(d[1], d[0]));
      const Point origin = start ? p[0] : p[3];
      if (start == (source->parameter_end < source->parameter_start)) { a = mul(a, -1); c = mul(c, -1); }
      p = {origin, add(origin, a), add(origin, add(mul(a, 2), b)),
          add(origin, add(add(mul(a, 3), mul(b, 3)), c))};
    } else if (!start) std::ranges::reverse(p);
    if (start) return p;
    result = p;
  }
  return result;
}

Point outward_tangent(const Cubic& p) {
  for (std::size_t i = 1; i < p.size(); ++i)
    if (length(sub(p[0], p[i])) > kEpsilon) return unit(sub(p[0], p[i]));
  return {};
}

double outward_curvature(const Cubic& p) {
  const Point velocity = mul(sub(p[0], p[1]), 3);
  const Point acceleration = mul(add(sub(p[2], mul(p[1], 2)), p[0]), 6);
  const double speed = length(velocity);
  return speed > kEpsilon
      ? (velocity.x * acceleration.y - velocity.y * acceleration.x) / (speed * speed * speed)
       : 0.0;
}

#include "generate_extend_stabilization.inc"

CanonicalPath natural_extension(const Cubic& p, double distance, core::EvaluationQuality quality) {
  // Continue the endpoint segment's polynomial outside its original parameter range.
  const Point a = sub(p[1], p[0]);
  // A collapsed endpoint handle has no regular polynomial tangent. Use the
  // first meaningful control direction rather than doubling back into the source.
  if (length(a) <= kEpsilon) return line_path(p[0], outward_tangent(p), distance);
  const Point b = add(sub(p[2], mul(p[1], 2)), p[0]);
  const Point c = sub(add(p[3], mul(p[1], 3)), add(mul(p[2], 3), p[0]));
  double span = std::min(1.0, distance / std::max(kEpsilon, 3 * length(a)));
  for (int iteration = 0; iteration < 48; ++iteration, span *= 2) {
    const Point first = mul(a, -span), second = mul(b, span * span);
    const Cubic extended{p[0], add(p[0], first), add(p[0], add(mul(first, 2), second)),
        add(p[0], sub(add(mul(first, 3), mul(second, 3)), mul(c, span * span * span)))};
    const auto table = build_arc_length_table(cubic_path(extended), quality);
    if (!table.contours.empty() && table.contours[0].length >= distance)
      return path_interval(table, 0, 0, distance / table.contours[0].length);
  }
  return line_path(p[0], outward_tangent(p), distance);
}

CanonicalPath reflective_extension(const CanonicalPath& source, const Cubic& p,
                                    bool start, double distance, core::EvaluationQuality quality) {
  const auto table = build_arc_length_table(source, quality);
  if (table.contours.empty() || table.contours[0].length <= kEpsilon)
    return line_path(p[0], outward_tangent(p), distance);
  const double total = table.contours[0].length;
  const double fraction = std::min(1.0, distance / total);
  auto result = start ? path_interval(table, 0, 0, fraction)
                      : reverse_path(path_interval(table, 0, 1 - fraction, 1));
  const Point tangent = outward_tangent(p);
  for (auto& e : result.elements) {
    const int count = e.verb == PathVerb::cubic ? 3 : e.verb == PathVerb::quadratic ? 2 : 1;
    for (int i = 0; i < count; ++i)
      e.points[i] = sub(e.points[i], mul(tangent, 2 * dot(sub(e.points[i], p[0]), tangent)));
  }
  // Once the reflected source has been traversed, continue its far tangent.
  if (distance > total && result.elements.size() > 1) {
    const auto end = terminal(result, false);
    if (end) result.elements.push_back(line_path((*end)[0], outward_tangent(*end),
                                                 distance - total).elements.back());
  }
  return result;
}

CanonicalPath soft_extension(const Cubic& p, double distance, core::EvaluationQuality quality) {
  const Point t = outward_tangent(p), n{-t.y, t.x};
  const double curvature = outward_curvature(p);
  if (std::abs(curvature) <= kEpsilon) return line_path(p[0], t, distance);
  // Match endpoint curvature, fade it to zero over a short shoulder, then
  // continue straight. Limit the settled tangent deflection to about 3 degrees.
  const double h = std::min(distance * 0.1, 0.1 / std::abs(curvature));
  const Point turn = mul(n, curvature * h * h);
  auto result = cubic_path({p[0], add(p[0], mul(t, h / 3)),
      add(p[0], add(mul(t, 2 * h / 3), mul(turn, 1.0 / 6))),
      add(p[0], add(mul(t, h), mul(turn, 1.0 / 3)))});
  const auto table = build_arc_length_table(result, quality);
  const double used = table.contours.empty() ? 0.0 : table.contours[0].length;
  const Point end = endpoint(result.elements.back());
  result.elements.push_back(line_path(end, unit(add(t, mul(n, curvature * h / 2))),
                                      std::max(0.0, distance - used)).elements.back());
  return result;
}

CanonicalPath arc_extension(const Cubic& p, double distance, std::size_t budget, bool& overflow) {
  const Point t = outward_tangent(p), n{-t.y, t.x};
  const double curvature = outward_curvature(p);
  if (std::abs(curvature) * distance < 1.0e-7) return line_path(p[0], t, distance);
  const double sweep = curvature * distance;
  const double count = std::ceil(std::abs(sweep) / (std::numbers::pi / 4));
  if (!std::isfinite(count) || count > static_cast<double>(budget)) {
    overflow = true; return {};
  }
  const auto segments = static_cast<std::size_t>(std::max(1.0, count));
  const double step = sweep / static_cast<double>(segments);
  const double handle = 4 * std::tan(step / 4) / (3 * curvature);
  const auto position = [&](double a) {
    return add(p[0], add(mul(t, std::sin(a) / curvature),
        mul(n, 2 * std::pow(std::sin(a / 2), 2) / curvature)));
  };
  const auto tangent = [&](double a) { return add(mul(t, std::cos(a)), mul(n, std::sin(a))); };
  CanonicalPath result;
  result.elements.push_back({PathVerb::move, {{p[0], {}, {}}}});
  for (std::size_t i = 0; i < segments; ++i) {
    const double a = static_cast<double>(i) * step, b = static_cast<double>(i + 1) * step;
    result.elements.push_back({PathVerb::cubic, {{add(position(a), mul(tangent(a), handle)),
        sub(position(b), mul(tangent(b), handle)), position(b)}}});
  }
  return result;
}

CanonicalPath extension(const CanonicalPath& source, bool start, double distance,
                        ExtendCurveMode mode, core::EvaluationQuality quality,
                        std::size_t budget, bool& overflow, std::optional<double> bending) {
  if (distance <= kEpsilon) return {};
  auto p = terminal(source, start);
  if (!p) return {};
  if (bending && mode != ExtendCurveMode::linear && mode != ExtendCurveMode::reflective)
    p = stabilized_terminal(*p, *bending, distance);
  switch (mode) {
    case ExtendCurveMode::natural: return natural_extension(*p, distance, quality);
    case ExtendCurveMode::linear: return line_path((*p)[0], outward_tangent(*p), distance);
    case ExtendCurveMode::soft: return soft_extension(*p, distance, quality);
    case ExtendCurveMode::reflective: return reflective_extension(source, *p, start, distance, quality);
    case ExtendCurveMode::arc: return arc_extension(*p, distance, budget, overflow);
  }
  return {};
}

bool update_bounds(CanonicalPath& path) {
  for (const auto& e : path.elements)
    for (int i = 0; i < point_math::control_point_count(e.verb); ++i)
      if (!point_math::finite_point(e.points[static_cast<std::size_t>(i)])) return false;
  point_math::update_bounds(path);
  return std::isfinite(path.bounds.width) && std::isfinite(path.bounds.height);
}

}  // namespace

std::vector<ExtendCurveBending> sample_extend_bending(
    const CanonicalPath& path, double distance, core::EvaluationQuality quality) {
  std::vector<ExtendCurveBending> result;
  for (std::size_t begin = 0; begin < path.elements.size();) {
    std::size_t end = begin + 1;
    while (end < path.elements.size() && path.elements[end].verb != PathVerb::move) ++end;
    CanonicalPath contour;
    contour.elements.assign(path.elements.begin() + begin, path.elements.begin() + end);
    for (auto span : path.cubic_sources) {
      if (span.element < begin || span.element >= end || !span.matches(path)) continue;
      span.element -= begin;
      contour.cubic_sources.push_back(span);
    }
    const auto table = build_arc_length_table(contour, quality);
    if (table.contours.empty() || table.contours[0].closed || table.contours[0].length <= kEpsilon)
      result.push_back({});
    else result.push_back({stable_curvature(contour, table, true, distance),
                          stable_curvature(contour, table, false, distance), true});
    begin = end;
  }
  return result;
}

GenerateResult evaluate_extend_curve(const std::vector<CanonicalPath>& input,
    const core::GenerateModifierIntent& intent, std::size_t max_output_segments,
    const GenerateEvaluationContext& context) {
  GenerateResult result;
  std::size_t used{};
  std::uint32_t contour_index{};
  std::vector<std::vector<const ExtendCurveSample*>> samples(input.size());
  for (const auto& sample : context.extend_samples)
    if (sample.source_index < samples.size()) samples[sample.source_index].push_back(&sample);
  for (std::size_t source_index = 0; source_index < input.size(); ++source_index) {
    const auto& source = input[source_index];
    const auto bending = intent.extend_stabilize && intent.extend_mode != ExtendCurveMode::linear &&
        intent.extend_mode != ExtendCurveMode::reflective
        ? sample_extend_bending(source, intent.extend_distance, context.quality) : std::vector<ExtendCurveBending>{};
    std::size_t source_contour{};
    CanonicalPath output;
    output.fill_rule = source.fill_rule;
    for (std::size_t begin = 0; begin < source.elements.size(); ++contour_index, ++source_contour) {
      std::size_t end = begin + 1;
      while (end < source.elements.size() && source.elements[end].verb != PathVerb::move) ++end;
      CanonicalPath contour;
      contour.elements.assign(source.elements.begin() + begin, source.elements.begin() + end);
      for (auto span : source.cubic_sources) {
        if (span.element < begin || span.element >= end || !span.matches(source)) continue;
        span.element -= begin;
        contour.cubic_sources.push_back(span);
      }
      const bool closed = std::ranges::any_of(contour.elements,
          [](const auto& e) { return e.verb == PathVerb::close; });
      // A point-level Input extends only the ends whose end anchor it selects:
      // the start anchor is the contour's move element, the end anchor ends its last element.
      const auto end_held = [&](bool start) {
        return context.input_held && context.input_held(source, start ? begin : end - 1);
      };
      const auto distance_at = [&](bool start) {
        if (closed || contour.elements.size() < 2 || !(start ? intent.extend_start : intent.extend_end)) return 0.0;
        if (end_held(start)) return 0.0;
        const Point p = start ? contour.elements.front().points[0] : endpoint(contour.elements.back());
        const auto component_context = context.for_component(source, start ? begin : end - 1);
        const double value = component_context.value(core::kExtendDistance, intent.extend_distance, p, contour_index);
        return std::isfinite(value) ? std::clamp(value, -1e9, 1e9) : 0.0;
      };
      const double start_distance = distance_at(true), end_distance = distance_at(false);
      const auto estimate = [&](bool start) -> std::optional<double> {
        if (bending.empty() || !bending[source_contour].valid) return {};
        double sum = start ? bending[source_contour].start : bending[source_contour].end, weight = 1.0;
        for (const auto* entry : samples[source_index]) {
          const auto& sample = *entry;
          if (sample.contours.size() != bending.size() ||
              !sample.contours[source_contour].valid) continue;
          const auto& value = sample.contours[source_contour];
          sum += (start ? value.start : value.end) * sample.weight;
          weight += sample.weight;
        }
        return sum / weight;
      };
      auto prefix = extension(contour, true, start_distance, intent.extend_mode,
                               context.quality, max_output_segments - used, result.overflow, estimate(true));
      auto suffix = extension(contour, false, end_distance, intent.extend_mode,
                               context.quality, max_output_segments - used, result.overflow, estimate(false));
      if (result.overflow) return result;
      const auto prefix_begin = output.elements.size();
      if (!prefix.elements.empty()) {
        prefix = reverse_path(prefix);
        output.elements.insert(output.elements.end(), prefix.elements.begin(), prefix.elements.end());
      }
      if (output.elements.size() > prefix_begin)
        output.selections.push_back({{intent.id, "generated/start"}, prefix_begin, output.elements.size()});
      const auto original_begin = output.elements.size();
      const auto source_offset = output.elements.size() - (prefix.elements.empty() ? 0 : 1);
      for (auto span : contour.cubic_sources) {
        span.element += source_offset;
        output.cubic_sources.push_back(span);
      }
      output.elements.insert(output.elements.end(), contour.elements.begin() + (prefix.elements.empty() ? 0 : 1),
                              contour.elements.end());
      output.selections.push_back({{intent.id, "generated/original"}, original_begin, output.elements.size()});
      const auto suffix_begin = output.elements.size();
      if (!suffix.elements.empty())
        output.elements.insert(output.elements.end(), suffix.elements.begin() + 1, suffix.elements.end());
      if (output.elements.size() > suffix_begin)
        output.selections.push_back({{intent.id, "generated/end"}, suffix_begin, output.elements.size()});
      used += static_cast<std::size_t>(std::ranges::count_if(contour.elements, [](const auto& e) {
        return e.verb != PathVerb::move && e.verb != PathVerb::close;
      })) + (prefix.elements.empty() ? 0 : prefix.elements.size() - 1) +
            (suffix.elements.empty() ? 0 : suffix.elements.size() - 1);
      if (used > max_output_segments) { result.overflow = true; return result; }
      begin = end;
    }
    if (!update_bounds(output)) { result.overflow = true; return result; }
    result.paths.emplace_back(std::move(output), GenerateRole::primary, source_index);
  }
  return result;
}

}  // namespace vecto::geometry
