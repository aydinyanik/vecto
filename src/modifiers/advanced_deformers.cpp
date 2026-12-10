#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/cubic_interpolation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/envelope_path_projection.hpp"
#include "vecto/core/point_population.hpp"
#include "path_field_influence.hpp"
#include "mobius_deformer_map.hpp"
#include "julia_deformer_map.hpp"
#include "spline_deformer_map.hpp"
#include "spline_deformer_clip.hpp"
#include "rig_binding_map.hpp"
#include "puppet_plan.hpp"
#include "../evaluation/scalar_noise_evaluator.hpp"
#include "../geometry/point_math.hpp"

#include "curl.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <ranges>
#include <span>

namespace vecto::core {
namespace {

using geometry::point_math::finite_point;
using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::lerp;
using geometry::point_math::maximum_scale;
using geometry::point_math::cubic_point;
using geometry::point_math::include_point;

// A raster frame mapped as lines through evenly sampled points: far off a Puppet's mesh
// an adaptive refit would subdivide at length for an outline nobody sees.
std::shared_ptr<const CanonicalPath> map_frame_outline(const CanonicalPath& input,
                                                       const std::function<Point(Point)>& map) {
  constexpr int kSamples = 24;
  auto output = std::make_shared<CanonicalPath>();
  Rect bounds{};
  bool first = true;
  const auto emit = [&](PathVerb verb, Point point) {
    const Point mapped = map(point);
    output->elements.push_back({verb, {mapped, {}, {}}});
    include_point(bounds, first, mapped);
  };
  Point current{}, start{};
  const auto sample = [&](auto&& at) {
    for (int k = 1; k <= kSamples; ++k) emit(PathVerb::line, at(double(k) / kSamples));
  };
  for (const auto& element : input.elements) {
    const auto& p = element.points;
    if (element.verb == PathVerb::move) {
      current = start = p[0];
      emit(PathVerb::move, current);
      continue;
    }
    if (element.verb == PathVerb::line) sample([&](double t) { return lerp(current, p[0], t); }), current = p[0];
    else if (element.verb == PathVerb::quadratic)
      sample([&](double t) { return lerp(lerp(current, p[0], t), lerp(p[0], p[1], t), t); }), current = p[1];
    else if (element.verb == PathVerb::cubic)
      sample([&](double t) { return cubic_point(current, p[0], p[1], p[2], t); }), current = p[2];
    else if (element.verb == PathVerb::close) {
      if (current != start) sample([&](double t) { return lerp(current, start, t); });
      output->elements.push_back({PathVerb::close, {}});
      current = start;
    }
  }
  output->bounds = first ? Rect{} : bounds;
  return output;
}

double tolerance_for(const BendEvaluationContext& context) noexcept {
  // Advanced deformers always evaluate at the canonical final-quality tolerance.
  return 0.01 / std::max(1.0e-12, maximum_scale(context.host_to_document));
}

template<class Map>
std::array<Point, 2> mapped_cubic_controls(const Map& map, double t0, double t1,
                                         Point p0, Point p1) {
  // A shared derivative at each subdivision boundary preserves smooth optical
  // normals. Chord-only subdivision loses these even at a small position error.
  const auto tangent = [&](double t) {
    const double before = std::max(0.0, t - 1.0e-6);
    const double after = std::min(1.0, t + 1.0e-6);
    return mul(sub(map(after), map(before)), (t1 - t0) / (3 * (after - before)));
  };
  return {add(p0, tangent(t0)), sub(p1, tangent(t1))};
}

Point quadratic(Point p0, Point p1, Point p2, double t) noexcept {
  const double u = 1.0 - t;
  return add(add(mul(p0, u * u), mul(p1, 2.0 * u * t)), mul(p2, t * t));
}

Point hermite(Point p0, Point p1, Point m0, Point m1, double t) noexcept {
  const double t2 = t * t, t3 = t2 * t;
  return add(add(mul(p0, 2.0 * t3 - 3.0 * t2 + 1.0),
                 mul(m0, t3 - 2.0 * t2 + t)),
             add(mul(p1, -2.0 * t3 + 3.0 * t2), mul(m1, t3 - t2)));
}

struct NoiseEvaluationPlan final {
  double maximum_scale{1.0};
  double curl_derivative_bound{1.0};
};

NoiseEvaluationPlan make_noise_plan(const BendIntent& intent) noexcept {
  NoiseEvaluationPlan plan;
  const auto count = intent.noise.family == ScalarNoiseFamily::cellular ? 1U : intent.noise.octaves;
  double amplitude = 1.0, scale = 1.0, derivative_weight{}, normalization{};
  for (std::uint32_t octave = 0; octave < count; ++octave) {
    normalization += amplitude; plan.maximum_scale = scale;
    derivative_weight += amplitude * scale;
    amplitude *= intent.noise.roughness; scale *= 2.0;
  }
  if (normalization > 0.0)
    plan.curl_derivative_bound = 3.75 * derivative_weight / normalization;
  return plan;
}

Point map_spline(Point point, const BendIntent& intent, Rect scope,
                 const BendEvaluationContext& context) noexcept {
  if (!context.spline_path) return point;
  const auto plan = context.spline_plan ? context.spline_plan : prepare_spline_deformer(context);
  return map_spline_deformer(point, intent, scope, *plan);
}

Point map_grid(Point point, const BendIntent& intent, Rect scope) noexcept {
  if (intent.grid_knots.empty() || scope.width == 0.0 || scope.height == 0.0) return point;
  const double u = (point.x - scope.x) / scope.width;
  const double v = (point.y - scope.y) / scope.height;
  const double grid_u = u * (intent.grid_columns - 1);
  const double grid_v = v * (intent.grid_rows - 1);
  const int column = std::clamp(static_cast<int>(std::floor(grid_u)), 0,
                                static_cast<int>(intent.grid_columns) - 2);
  const int row = std::clamp(static_cast<int>(std::floor(grid_v)), 0,
                             static_cast<int>(intent.grid_rows) - 2);
  const double local_u = grid_u - column, local_v = grid_v - row;
  const auto& p00 = intent.grid_knots[static_cast<std::size_t>(row) * intent.grid_columns + column];
  const auto& p10 = intent.grid_knots[static_cast<std::size_t>(row) * intent.grid_columns + column + 1];
  const auto& p01 = intent.grid_knots[static_cast<std::size_t>(row + 1) * intent.grid_columns + column];
  const auto& p11 = intent.grid_knots[static_cast<std::size_t>(row + 1) * intent.grid_columns + column + 1];
  const Point top = hermite(p00.position, p10.position, p00.handle_u, p10.handle_u, local_u);
  const Point bottom = hermite(p01.position, p11.position, p01.handle_u, p11.handle_u, local_u);
  const Point dv0 = lerp(p00.handle_v, p10.handle_v, local_u);
  const Point dv1 = lerp(p01.handle_v, p11.handle_v, local_u);
  const Point mapped = hermite(top, bottom, dv0, dv1, local_v);
  return {scope.x + mapped.x * scope.width, scope.y + mapped.y * scope.height};
}

Point map_noise(Point point, Point tangent, const BendIntent& intent, Rect scope,
                const NoiseEvaluationPlan& plan, AffineTransform world) noexcept {
  Point current = point;
  const double tangent_length = std::hypot(tangent.x, tangent.y);
  const Point direction = intent.noise_direction_mode == NoiseDirection::normal &&
          tangent_length > 1.0e-12
      ? Point{-tangent.y / tangent_length, tangent.x / tangent_length}
      : Point{std::cos(intent.noise_direction * std::numbers::pi / 180.0),
              std::sin(intent.noise_direction * std::numbers::pi / 180.0)};
  for (std::uint32_t iteration = 0; iteration < intent.noise_iterations; ++iteration) {
    const Point local=transform_point(scalar_noise_mapping_transform(intent.noise.mapping,scope,world),current);
    const auto sample = [&](Point position) { return sample_scalar_noise(intent.noise, {1, 1}, position); };
    Point field{};
    if (intent.noise.family == ScalarNoiseFamily::curl_flow) {
      // Differentiate the shared signal in noise space; retain the deformer-only
      // bounded curl-vector response and cage-aspect correction.
      const double epsilon = 1.0e-3 / plan.maximum_scale;
      const double step = epsilon / intent.noise.frequency;
      const auto left = sample({local.x - step, local.y}), right = sample({local.x + step, local.y});
      const auto top = sample({local.x, local.y - step}), bottom = sample({local.x, local.y + step});
      if (!left || !right || !top || !bottom) return point;
      const Point gradient{(*right - *left) / (2 * epsilon), (*bottom - *top) / (2 * epsilon)};
      const double axis_scale = std::min(scope.width, scope.height);
      field = {gradient.y * axis_scale / scope.height,
               -gradient.x * axis_scale / scope.width};
      const double offset_gain = std::clamp(1.0 + intent.noise_offset * 2.0, 0.0, 2.0);
      field = mul(field, 0.5 * offset_gain / plan.curl_derivative_bound);
      const double magnitude = std::hypot(field.x, field.y);
      const double maximum_magnitude = 0.5 * offset_gain;
      if (magnitude > maximum_magnitude && magnitude > 1.0e-15)
        field = mul(field, maximum_magnitude / magnitude);
    } else {
      const auto value = sample(local);
      if (!value) return point;
      field = mul(direction, *value * 0.5 + intent.noise_offset);
    }
    current = add(current, mul(field, intent.noise_strength));
    if (!finite_point(current)) return point;
  }
  return current;
}

void map_noise_batch(std::span<const Point> points, std::span<const Point> tangents,
                     std::span<Point> output, const BendIntent& intent, Rect scope,
                     const NoiseEvaluationPlan& plan, AffineTransform world) noexcept {
  for (std::size_t index = 0; index < points.size(); ++index)
    output[index] = map_noise(points[index], tangents[index], intent, scope, plan, world);
}

#include "advanced_deformer_path_map.inc"

}  // namespace

Point advanced_deformer_point(Point point, const BendIntent& intent, Rect scope,
                              const BendEvaluationContext& context) noexcept {
  if (context.projective) {
    const auto mapped = context.projective->in_front(point) ? context.projective->map(point) : std::nullopt;
    return mapped.value_or(Point{std::numeric_limits<double>::quiet_NaN(),
                                 std::numeric_limits<double>::quiet_NaN()});
  }
  if (intent.kind == DeformerKind::spline) return map_spline(point, intent, scope, context);
  if (intent.kind == DeformerKind::rig_binding)
    return context.rig_binding_plan
        ? map_rig_binding(point, *context.rig_binding_plan, context.rig_binding_part, context.puppet_part)
        : point;
  // Envelope handles its own cage, including a degenerate one in Destinations mode.
  if (intent.kind == DeformerKind::envelope) return envelope_map_point(intent, scope, point);
  if (scope.width == 0.0 || scope.height == 0.0) return point;
  const double u = (point.x - scope.x) / scope.width;
  const double v = (point.y - scope.y) / scope.height;
  switch (intent.kind) {
    case DeformerKind::perspective: {
      const double horizontal = 1.0 + intent.perspective_horizontal * (u - 0.5);
      const double vertical = 1.0 + intent.perspective_vertical * (v - 0.5);
      return {scope.x + scope.width * (0.5 + (u - 0.5) * vertical),
              scope.y + scope.height * (0.5 + (v - 0.5) * horizontal)};
    }
    case DeformerKind::grid_warp: return map_grid(point, intent, scope);
    case DeformerKind::noise:
      return map_noise(point, {1.0, 0.0}, intent, scope, make_noise_plan(intent), context.host_to_document);
    case DeformerKind::mobius: return MobiusPointMap{intent, scope}.map(point);
    case DeformerKind::julia: return JuliaPointMap{intent, scope}.map(point);
    case DeformerKind::circle_inversion: {
      if (intent.inversion_strength == 0.0) return point;
      const Point center{scope.x + intent.radial_center.x * scope.width,
                         scope.y + intent.radial_center.y * scope.height};
      const Point delta = sub(point, center);
      const double radius = intent.radial_radius * std::min(scope.width, scope.height);
      const double distance = std::hypot(delta.x, delta.y);
      // Exact circle inversion outside the finite core. Linear continuation
      // inside it is continuous and keeps the otherwise undefined center fixed.
      const double denominator = std::max(distance, radius * intent.inversion_center_limit);
      if (denominator <= 0.0) return point;
      const double ratio = radius / denominator;
      return add(center, mul(delta, std::lerp(1.0, ratio * ratio, intent.inversion_strength)));
    }
    case DeformerKind::bulge_pinch: {
      const Point center{scope.x + intent.radial_center.x * scope.width,
                         scope.y + intent.radial_center.y * scope.height};
      const Point delta = sub(point, center);
      const double radius = intent.radial_radius * std::min(scope.width, scope.height);
      const double distance = std::hypot(delta.x, delta.y);
      if (distance >= radius || radius <= 1.0e-12) return point;
      const double t = distance / radius;
      const double scale_weight = evaluate_spline_profile(intent.radial_scale_profile, t).value_or(0.0);
      const double rotation_weight = evaluate_spline_profile(intent.radial_rotation_profile, t).value_or(0.0);
      const double scale = std::lerp(1.0, intent.radial_scale, scale_weight);
      const double angle = intent.radial_rotation * rotation_weight * std::numbers::pi / 180.0;
      return {center.x + scale * (delta.x * std::cos(angle) - delta.y * std::sin(angle)),
              center.y + scale * (delta.x * std::sin(angle) + delta.y * std::cos(angle))};
    }
    default: return point;
  }
}

BendEvaluationResult evaluate_advanced_deformer_path(
    const std::shared_ptr<const CanonicalPath>& input, const BendIntent& intent,
    Rect scope, const BendEvaluationContext& context) {
  BendEvaluationResult result; result.path = input;
  if (!input || input->elements.empty()) {
    result.warning = std::string(deformer_kind_name(intent.kind)) + " input is empty";
    result.passthrough = true; return result;
  }
  if (intent.kind == DeformerKind::rig_binding) {
    // The evaluator reports why a plan is missing; the input passes through.
    if (!context.rig_binding_plan) {
      result.passthrough = true;
      return result;
    }
    if (context.raster_frame && context.puppet_plan) {
      result.path = map_frame_outline(*input, [&](Point p) { return advanced_deformer_point(p, intent, scope, context); });
      return result;
    }
    return map_path(input, intent, scope, context);
  }
  if (intent.kind == DeformerKind::envelope) {
    // Envelope handles its own cage, a degenerate one included (envelope_map_point). A Perspective
    // Envelope without Field influence maps the path exactly (lines) and with adaptively subdivided
    // cubics (envelope_path_projection.hpp); with influence it blends per point like Bilinear.
    const auto homography = envelope_homography(intent, scope);
    if (homography && !context.influence && !context.component_influence && !context.field_value && !context.parameter_value) {
      std::size_t segments{};
      auto projected = project_envelope_path(*input, *homography, tolerance_for(context), &segments);
      if (!projected) {
        result.warning = "Perspective Envelope: the artwork reaches beyond the corners' horizon; input is passed through";
        result.passthrough = true; return result;
      }
      result.path = std::make_shared<const CanonicalPath>(std::move(*projected));
      result.subdivided_segments = segments;
      return result;
    }
    return map_path(input, intent, scope, context);
  }
  if (scope.width == 0.0 || (scope.height == 0.0 && intent.kind != DeformerKind::spline)) {
    result.warning = std::string(deformer_kind_name(intent.kind)) +
        " cage extent is zero; input is passed through";
    result.passthrough = true; return result;
  }
  if (!context.parameter_value && intent.kind == DeformerKind::mobius && !MobiusPointMap{intent, scope}.valid()) {
    result.warning = "Möbius coefficients are degenerate (ad − bc = 0) or the cage is invalid; input is passed through";
    result.passthrough = true; return result;
  }
  if (!context.field_value && intent.kind == DeformerKind::noise && intent.noise_strength == 0.0)
    return result;
  if (intent.kind == DeformerKind::julia && !JuliaPointMap{intent, scope}.valid()) {
    result.warning = "Julia Distance Warp parameters or cage are invalid; input is passed through";
    result.passthrough = true; return result;
  }
  if (intent.kind == DeformerKind::spline && !context.spline_path) {
    result.warning = "Spline reference is absent or unavailable; input is passed through";
    result.passthrough = true; return result;
  }
  if (intent.kind == DeformerKind::curl) return evaluate_curl_path(input, intent, context);
  if (intent.kind == DeformerKind::spline) {
    auto prepared = context;
    if (!prepared.spline_plan) prepared.spline_plan = prepare_spline_deformer(context);
    const auto clipped = spline_clip::clip_to_spline(input, intent, scope, *prepared.spline_plan, tolerance_for(context));
    if (clipped.warning) { result.warning = clipped.warning; result.passthrough = true; return result; }
    if (clipped.path->elements.empty()) { result.path = clipped.path; return result; }
    return map_path(clipped.path, intent, scope, prepared);
  }
  return map_path(input, intent, scope, context);
}

}  // namespace vecto::core
