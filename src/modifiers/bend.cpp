#include "vecto/core/evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/point_population.hpp"
#include "path_field_influence.hpp"
#include "fit_curve_map.hpp"
#include "bend_path_storage.hpp"
#include "mobius_deformer_map.hpp"
#include "julia_deformer_map.hpp"
#include "grid_snap_path.hpp"
#include "inflate_path.hpp"
#include "angle_snap_path.hpp"
#include "slice_extend_path.hpp"
#include "path_following_wave.hpp"
#include "wave_profile.hpp"
#include "../evaluation/scalar_noise_evaluator.hpp"
#include "../geometry/point_math.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <numbers>
#include <numeric>

namespace vecto::core {
namespace {

struct UniformBendMap {
  bool horizontal{}, limited{};
  double limit_start{}, limit_end{}, center{}, length{}, theta{}, radius{};
  UniformBendMap(const BendIntent& bend, Rect bounds) noexcept {
    horizontal = bend.axis == BendAxis::horizontal;
    limited = bend.mode == BendMode::limited;
    const double origin = horizontal ? bounds.x : bounds.y;
    const double extent = horizontal ? bounds.width : bounds.height;
    center = horizontal ? bounds.y + bounds.height * 0.5 : bounds.x + bounds.width * 0.5;
    limit_start = limited ? origin + extent * bend.start : origin;
    limit_end = limited ? origin + extent * bend.end : origin + extent;
    length = limit_end - limit_start;
    theta = bend.strength * std::numbers::pi / 180.0;
    radius = theta == 0.0 ? 0.0 : length / theta;
  }
  Point operator()(Point point) const noexcept {
    if (theta == 0.0 || length == 0.0) return point;
    const double axis = horizontal ? point.x : point.y;
    const double perpendicular = horizontal ? point.y : point.x;
    const double clamped = limited ? std::clamp(axis, limit_start, limit_end) : axis;
    const double angle = (clamped - limit_start) / length * theta;
    const double extension = limited ? axis - clamped : 0.0;
    const double sine = std::sin(angle), cosine = std::cos(angle);
    const double offset = perpendicular - center;
    const double bent_axis = limit_start + radius * sine + extension * cosine - offset * sine;
    const double bent_perpendicular = center + radius * (1.0 - cosine) +
        extension * sine + offset * cosine;
    return horizontal ? Point{bent_axis, bent_perpendicular} : Point{bent_perpendicular, bent_axis};
  }
  double line_turn(Point start, Point end) const noexcept {
    const double travel = horizontal ? end.x - start.x : end.y - start.y;
    return std::abs(travel / length * theta);
  }
  bool line_within_tolerance(Point start, Point end, double tolerance) const noexcept {
    const double a = horizontal ? start.x : start.y, b = horizontal ? end.x : end.y;
    if (limited) {
      const double low = std::min(a, b), high = std::max(a, b);
      if (high <= limit_start || low >= limit_end) return true;  // Affine continuation.
      if (low < limit_start || high > limit_end) return false;  // Crosses a limit kink.
    }
    const double u = horizontal ? start.y : start.x, v = horizontal ? end.y : end.x;
    const double angle = line_turn(start, end);
    const double radial = std::max(std::abs(radius - (u - center)), std::abs(radius - (v - center)));
    // For a line inside the cage (or Unlimited), the second derivative is
    // bounded by |r| * angle^2 + 2 * |perpendicular travel * angle|. The chord
    // error is at most that bound / 8 over t in [0,1]. Limit crossings retain
    // adaptive probes because the native tangent extension can have a kink.
    return radial * angle * angle + 2.0 * std::abs((v - u) * angle) <= 8.0 * tolerance;
  }
};

double maximum_scale(AffineTransform transform) noexcept {
  const double scale = geometry::point_math::maximum_scale(transform);
  return is_finite(scale) ? scale : 0.0;
}

double local_tolerance(const BendEvaluationContext& context) noexcept {
  const bool final = context.quality == EvaluationQuality::final;
  const double scale = maximum_scale(final ? context.host_to_document
                                           : context.host_to_view);
  const double target = final ? 0.01 :
      context.quality == EvaluationQuality::interactive ? 1.0 : 0.25;
  return target / std::max(scale, 1.0e-12);
}

using geometry::point_math::cubic_point;
using geometry::point_math::lerp;
using geometry::point_math::lerp_exact;

Point quadratic(Point start, Point control, Point end, double t) noexcept {
  const double u = 1.0 - t;
  return {u * u * start.x + 2.0 * u * t * control.x + t * t * end.x,
          u * u * start.y + 2.0 * u * t * control.y + t * t * end.y};
}

double point_line_distance(Point point, Point start, Point end) noexcept {
  const double dx = end.x - start.x, dy = end.y - start.y;
  const double denominator = dx * dx + dy * dy;
  if (denominator <= 1.0e-30) return std::hypot(point.x - start.x, point.y - start.y);
  const double t = std::clamp(((point.x - start.x) * dx +
      (point.y - start.y) * dy) / denominator, 0.0, 1.0);
  return std::hypot(point.x - (start.x + t * dx), point.y - (start.y + t * dy));
}

using geometry::point_math::finite_point;
using geometry::point_math::include_point;

struct SourceContour final {
  std::vector<Point> points;
  std::vector<std::pair<std::size_t, double>> sources;
  std::size_t closing_element{};
  bool closed{};
};

void flatten_source_segment(const std::function<Point(double)>& source,
                            double tolerance, SourceContour& contour, std::size_t element,
                            std::size_t* remaining = nullptr) {
  auto recurse = [&](auto&& self, double t0, Point p0, double t1, Point p1,
                     unsigned depth) -> void {
    if (remaining && *remaining == 0) return;
    constexpr unsigned kMaximumDepth = 20;
    const double span = t1 - t0;
    const double mid_t = t0 + span * 0.5;
    const Point quarter = source(t0 + span * 0.25);
    const Point middle = source(mid_t);
    const Point three_quarters = source(t0 + span * 0.75);
    const double deviation = std::max({point_line_distance(quarter, p0, p1),
        point_line_distance(middle, p0, p1),
        point_line_distance(three_quarters, p0, p1)});
    if (depth < kMaximumDepth && deviation > tolerance) {
      self(self, t0, p0, mid_t, middle, depth + 1);
      self(self, mid_t, middle, t1, p1, depth + 1);
    } else {
      if (remaining) --*remaining;
      contour.points.push_back(p1);
      contour.sources.emplace_back(element, t1);
    }
  };
  recurse(recurse, 0.0, source(0.0), 1.0, source(1.0), 0);
}

std::vector<SourceContour> flatten_source_contours(
    const CanonicalPath& input, double tolerance, std::size_t* remaining = nullptr) {
  std::vector<SourceContour> contours;
  SourceContour contour;
  Point current{};
  Point start{};
  bool active{};
  const auto finish = [&] {
    if (!contour.points.empty()) contours.push_back(std::move(contour));
    contour = {};
    active = false;
  };
  for (std::size_t index = 0; index < input.elements.size(); ++index) {
    if (remaining) {
      if (*remaining == 0) break;
      --*remaining;
    }
    const auto& element = input.elements[index];
    if (element.verb == PathVerb::move) {
      finish();
      current = start = element.points[0];
      contour.points.push_back(current);
      contour.sources.emplace_back(index, 1.0);
      active = true;
    } else if (element.verb == PathVerb::line && active) {
      const Point first = current, last = element.points[0];
      flatten_source_segment([=](double t) { return lerp(first, last, t); },
                             tolerance, contour, index, remaining);
      current = last;
    } else if (element.verb == PathVerb::quadratic && active) {
      const Point first = current, control = element.points[0], last = element.points[1];
      flatten_source_segment([=](double t) { return quadratic(first, control, last, t); },
                             tolerance, contour, index, remaining);
      current = last;
    } else if (element.verb == PathVerb::cubic && active) {
      const Point first = current, control1 = element.points[0];
      const Point control2 = element.points[1], last = element.points[2];
      flatten_source_segment(
          [=](double t) { return cubic_point(first, control1, control2, last, t); },
          tolerance, contour, index, remaining);
      current = last;
    } else if (element.verb == PathVerb::close && active) {
      contour.closed = true;
      contour.closing_element = index;
      current = start;
      finish();
    }
  }
  finish();
  return contours;
}

Point normalized(Point value) noexcept {
  const double length = std::hypot(value.x, value.y);
  return length > 1.0e-12 ? Point{value.x / length, value.y / length} : Point{1.0, 0.0};
}

#include "spirograph_path.inc"

}  // namespace

bool deformer_is_identity(const BendIntent& deformer) noexcept {
  if (!deformer.enabled) return true;
  switch (deformer.kind) {
    case DeformerKind::bend:
    case DeformerKind::twist: return deformer.strength == 0.0;
    case DeformerKind::wave: return deformer.amplitude == 0.0 || deformer.frequency == 0.0;
    case DeformerKind::taper: return deformer.amount == 0.0;
    case DeformerKind::bulge_pinch:
      return deformer.radial_scale == 1.0 && deformer.radial_rotation == 0.0;
    case DeformerKind::circle_inversion: return deformer.inversion_strength == 0.0;
    case DeformerKind::mobius: return mobius_is_identity(deformer.mobius);
    case DeformerKind::julia: return deformer.julia.strength == 0.0;
    case DeformerKind::spirograph: return false;
    case DeformerKind::grid_snap: return false;
    case DeformerKind::inflate: return deformer.inflate.strength == 0;
    case DeformerKind::angle_snap: return deformer.angle_snap_strength == 0;
    case DeformerKind::slice_extend: return deformer.slice_extend.distance == 0;
    case DeformerKind::fit_curve: return deformer.fit_curve.strength == 0;
    case DeformerKind::rig_binding:
      return deformer.rig_binding.route.empty() || deformer.rig_binding.influence == 0;
    case DeformerKind::stroke_width: return deformer.stroke_width_scale == 1.0;
    case DeformerKind::envelope: return envelope_identity(deformer);
    case DeformerKind::perspective:
      return deformer.perspective_horizontal == 0.0 && deformer.perspective_vertical == 0.0;
    case DeformerKind::grid_warp: {
      if (deformer.grid_knots.size() != static_cast<std::size_t>(deformer.grid_columns) *
                                           deformer.grid_rows) return false;
      for (std::uint32_t row = 0; row < deformer.grid_rows; ++row) {
        for (std::uint32_t column = 0; column < deformer.grid_columns; ++column) {
          const auto& knot = deformer.grid_knots[
              static_cast<std::size_t>(row) * deformer.grid_columns + column];
          if (knot.position != Point{static_cast<double>(column) / (deformer.grid_columns - 1),
                                     static_cast<double>(row) / (deformer.grid_rows - 1)} ||
              knot.handle_u != Point{1.0 / (deformer.grid_columns - 1), 0.0} ||
              knot.handle_v != Point{0.0, 1.0 / (deformer.grid_rows - 1)}) return false;
        }
      }
      return true;
    }
    case DeformerKind::noise: return deformer.noise_strength == 0.0;
    case DeformerKind::spline: return false;
    case DeformerKind::curl:
      return (!deformer.curl_start && !deformer.curl_end) ||
          (deformer.start + deformer.curl_offset <= 0.0 &&
           deformer.end + deformer.curl_offset >= 1.0);
  }
  return true;
}

Point bend_point(Point point, const BendIntent& bend, Rect scope_bounds) noexcept {
  const bool horizontal = bend.axis == BendAxis::horizontal;
  const double axis_min = horizontal ? scope_bounds.x : scope_bounds.y;
  const double axis_extent = horizontal ? scope_bounds.width : scope_bounds.height;
  const double perpendicular_min = horizontal ? scope_bounds.y : scope_bounds.x;
  const double perpendicular_extent = horizontal ? scope_bounds.height : scope_bounds.width;
  const double axis = horizontal ? point.x : point.y;
  const double perpendicular = horizontal ? point.y : point.x;
  if (deformer_is_identity(bend)) return point;
  if (bend.kind == DeformerKind::grid_snap) return grid_snap_point(point, bend);
  if ((bend.kind == DeformerKind::wave &&
       bend.space_mode == DeformerSpaceMode::along_curve) ||
      bend.kind == DeformerKind::curl || bend.kind == DeformerKind::spirograph ||
      bend.kind == DeformerKind::stroke_width) {
    // Along Curve kinds require contour context and are evaluated by their
    // path evaluator. Their optional 2D Field mode continues below.
    return point;
  }
  if (bend.kind >= DeformerKind::envelope)
    return advanced_deformer_point(point, bend, scope_bounds);

  const double normalized = axis_extent != 0.0 ? (axis - axis_min) / axis_extent : 0.0;
  const double center_perpendicular = perpendicular_min + perpendicular_extent * 0.5;
  if (bend.kind == DeformerKind::wave) return wave_point(point, bend, scope_bounds);
  if (bend.kind == DeformerKind::twist) {
    const Point center{scope_bounds.x + scope_bounds.width * 0.5,
                       scope_bounds.y + scope_bounds.height * 0.5};
    const double x = point.x - center.x;
    const double y = point.y - center.y;
    const double radius = std::hypot(x, y);
    const double cage_radius = std::max(1.0e-12,
        std::hypot(scope_bounds.width, scope_bounds.height) * 0.5);
    const double radial_falloff = 1.0 - std::clamp(radius / cage_radius, 0.0, 1.0);
    const double angle = bend.strength * radial_falloff * std::numbers::pi / 180.0;
    const double sine = std::sin(angle), cosine = std::cos(angle);
    return {center.x + x * cosine - y * sine, center.y + x * sine + y * cosine};
  }
  if (bend.kind == DeformerKind::taper) {
    const double scale = 1.0 + bend.amount * 0.01 * (normalized * 2.0 - 1.0);
    const double tapered = center_perpendicular +
        (perpendicular - center_perpendicular) * scale;
    return horizontal ? Point{axis, tapered} : Point{tapered, axis};
  }

  return UniformBendMap(bend, scope_bounds)(point);
}

DeformerPointMapResult map_deformer_point(
    Point point, const BendIntent& authored, Rect scope_bounds,
    const BendEvaluationContext& context) noexcept {
  std::optional<BendIntent> sampled;
  return map_deformer_point(point, authored, scope_bounds, context, sampled);
}

DeformerPointMapResult map_deformer_point(
    Point point, const BendIntent& authored, Rect scope_bounds,
    const BendEvaluationContext& context, std::optional<BendIntent>& sampled) noexcept {
  if (authored.kind == DeformerKind::fit_curve) return fit_curve_point(point, authored, context);
  double influence = 1.0;
  const bool fields = context.field_value || context.parameter_value;
  if (fields) {
    // Every Field-driven value is rewritten from `authored` below, so a copy
    // reused across points of the same deformer carries nothing over.
    if (!sampled) sampled = authored;
    apply_deformer_parameter_fields(*sampled, authored, context, point);
    if (context.field_value) {
      const auto field = context.field_value(point, nullptr, 0, deformer_field_base(authored));
      influence = deformer_field_parameter(*sampled) ? std::clamp(field.mask, 0.0, 1.0) : field.weighted();
      apply_deformer_field_value(*sampled, field.value);
    }
  }
  const auto& deformer = fields ? *sampled : authored;
  // A Loop Wave's cage map folds, which rules out Material but not geometry.
  const bool point_map = deformer.kind == DeformerKind::wave
      ? deformer.space_mode != DeformerSpaceMode::along_curve
      : deformer_has_material_point_map(deformer);
  if (deformer.kind != DeformerKind::grid_snap && !point_map) {
    return {std::nullopt,
            std::string(deformer_material_mapping_reason(deformer))};
  }
  if (deformer.kind == DeformerKind::spline && !context.spline_path) {
    return {std::nullopt,
            "Spline reference is absent or unavailable"};
  }
  if (deformer.kind == DeformerKind::mobius &&
      !mobius_is_identity(deformer.mobius) && !MobiusPointMap{deformer, scope_bounds}.valid())
    return {std::nullopt, "Möbius coefficients are degenerate (ad − bc = 0) or the cage is invalid"};
  if (deformer.kind == DeformerKind::julia && !JuliaPointMap{deformer, scope_bounds}.valid())
    return {std::nullopt, "Julia Distance Warp parameters or cage are invalid"};
  Point mapped = deformer.kind == DeformerKind::grid_snap ? grid_snap_point(point, deformer) :
      deformer.kind >= DeformerKind::envelope
      ? advanced_deformer_point(point, deformer, scope_bounds, context)
      : bend_point(point, deformer, scope_bounds);
  if (context.field_value || context.influence) {
    if (!context.field_value) influence = std::clamp(context.influence(point), 0.0, 1.0);
    mapped = {point.x + (mapped.x - point.x) * influence,
              point.y + (mapped.y - point.y) * influence};
  }
  if (!finite_point(mapped))
    return {std::nullopt, "Deformer interior point map produced a non-finite point"};
  return {mapped, std::nullopt};
}

std::shared_ptr<const CanonicalPath> transform_canonical_path(
    const std::shared_ptr<const CanonicalPath>& path, AffineTransform transform) {
  if (!path || transform == AffineTransform{}) return path;
  auto output = std::make_shared<CanonicalPath>();
  output->elements = path->elements;
  output->fill_rule = path->fill_rule;
  output->selections = path->selections;
  output->contour_sources = path->contour_sources;
  Rect bounds;
  bool first = true;
  for (auto& element : output->elements) {
    std::size_t count{};
    switch (element.verb) {
      case PathVerb::move:
      case PathVerb::line: count = 1; break;
      case PathVerb::quadratic: count = 2; break;
      case PathVerb::cubic: count = 3; break;
      case PathVerb::close: break;
    }
    for (std::size_t index = 0; index < count; ++index) {
      element.points[index] = transform_point(transform, element.points[index]);
      include_point(bounds, first, element.points[index]);
    }
  }
  auto linear = transform;
  linear.tx = linear.ty = 0.0;
  for (auto source : path->cubic_sources) {
    if (!source.matches(*path)) continue;
    for (auto& point : source.fragment) point = transform_point(transform, point);
    for (auto& vector : source.derivative_controls) vector = transform_point(linear, vector);
    output->cubic_sources.push_back(source);
  }
  output->bounds = first ? Rect{} : bounds;
  return output;
}

BendEvaluationResult evaluate_bend_path(
    const std::shared_ptr<const CanonicalPath>& input, const BendIntent& bend,
    Rect scope_bounds, const BendEvaluationContext& context, AffineTransform input_to_host) {
  const bool uniform_bend = bend.kind == DeformerKind::bend && !context.field_value &&
      !context.parameter_value && !context.influence && !context.component_influence;
  const bool transform_input = input_to_host != AffineTransform{};
  if (transform_input && !uniform_bend)
    return evaluate_bend_path(transform_canonical_path(input, input_to_host), bend, scope_bounds, context);
  BendEvaluationResult result;
  result.path = input;
  const auto passthrough = [&] {
    result.path = transform_canonical_path(input, input_to_host);
    result.passthrough = true;
    return result;
  };
  const auto source_point = [&](Point point) {
    return transform_input ? transform_point(input_to_host, point) : point;
  };
  if (!input || input->elements.empty()) {
    result.warning = "Bend input is empty";
    return passthrough();
  }
  const double extent = bend.axis == BendAxis::horizontal
      ? scope_bounds.width : scope_bounds.height;
  if (!context.field_value && !context.parameter_value && deformer_is_identity(bend)) {
    return passthrough();
  }
  if (bend.kind == DeformerKind::fit_curve)
    return evaluate_fit_curve_path(input, bend, scope_bounds, context);
  if (bend.kind == DeformerKind::grid_snap)
    return evaluate_grid_snap_path(input, bend, context);
  if (bend.kind == DeformerKind::inflate)
    return evaluate_inflate_path(input, bend, context);
  if (bend.kind == DeformerKind::angle_snap)
    return evaluate_angle_snap_path(input, bend, context);
  if (bend.kind == DeformerKind::slice_extend)
    return evaluate_slice_extend_path(input, bend, context);
  if (bend.kind == DeformerKind::spirograph) {
    auto output = std::make_shared<CanonicalPath>();
    const double tolerance = local_tolerance(context);
    if (!valid_deformer_intent(bend) || !is_finite(tolerance) || tolerance <= 0.0 ||
        !evaluate_spirograph_path(*input, bend, tolerance, *output,
                                 result.subdivided_segments, context)) {
      result.warning = "Spirograph parameters are invalid or its subdivision budget was exceeded; input is passed through";
      return passthrough();
    }
    result.path = std::move(output);
    return result;
  }
  if (bend.kind >= DeformerKind::envelope)
    return evaluate_advanced_deformer_path(input, bend, scope_bounds, context);
  const bool uses_axis_extent = bend.kind == DeformerKind::bend ||
                                bend.kind == DeformerKind::taper ||
      (bend.kind == DeformerKind::wave && bend.space_mode == DeformerSpaceMode::field_2d);
  const bool uses_radial_cage = bend.kind == DeformerKind::twist ||
      (bend.kind == DeformerKind::wave && (bend.space_mode == DeformerSpaceMode::radial ||
                                           bend.space_mode == DeformerSpaceMode::angular));
  if ((uses_axis_extent && (!is_finite(extent) || extent == 0.0)) ||
      (uses_radial_cage && (scope_bounds.width == 0.0 || scope_bounds.height == 0.0))) {
    result.warning = std::string(deformer_kind_name(bend.kind)) +
        " cage extent is zero; input is passed through";
    return passthrough();
  }
  if (bend.kind == DeformerKind::bend && bend.mode == BendMode::limited &&
      bend.start == bend.end) {
    result.warning = "Bend limits are coincident; input is passed through";
    return passthrough();
  }

  const double tolerance = local_tolerance(context);
  if (!is_finite(tolerance) || tolerance <= 0.0) {
    result.warning = std::string(deformer_kind_name(bend.kind)) +
        " tolerance is invalid; input is passed through";
    return passthrough();
  }
  const UniformBendMap uniform_map(bend, scope_bounds);
  PathFieldInfluence field_influence{context, *input, &bend};
  std::optional<BendIntent> sampled_bend;
  if (!uniform_bend) sampled_bend.emplace(bend);
  auto point_context = context;
  point_context.influence = {};
  point_context.field_value = {};
  point_context.parameter_value = {};
  const auto map_point = [&](Point point, double t = 1.0) {
    if (uniform_bend) return uniform_map(point);
    field_influence.parameters(*sampled_bend, point, t);
    // One primary Field sample serves both the deformer value and the influence amount.
    const auto [value, amount] = field_influence.value_and_amount(point, t);
    apply_deformer_field_value(*sampled_bend, value);
    const auto mapped = map_deformer_point(point, *sampled_bend, scope_bounds, point_context);
    return lerp_exact(point, mapped.point.value_or(point), amount);
  };
  if (bend.kind == DeformerKind::wave && bend.space_mode == DeformerSpaceMode::along_curve) {
    auto output = uniform_bend ? geometry_detail::acquire_bend_path(input->elements.size())
                               : std::make_shared<CanonicalPath>();
    output->fill_rule = input->fill_rule;
    output->elements.reserve(input->elements.size());
    if (!evaluate_path_following_wave(*input, bend, tolerance, *output,
                                     result.subdivided_segments, context)) {
      result.warning = std::string(deformer_kind_name(bend.kind)) +
          " path-length evaluation exceeded its subdivision budget; input is passed through";
      result.passthrough = true;
      return result;
    }
    result.path = std::move(output);
    return result;
  }
  geometry_detail::BendElementScratch scratch;
  CanonicalPath work;
  work.elements = std::move(scratch.elements);
  work.elements.reserve(input->elements.size());
  auto* const output = &work;
  Rect bounds;
  bool first_bound = true;
  bool failed = false;
  // A whole-path output budget: the per-segment depth limit alone still lets an
  // extreme strength emit 2^20 lines for every source segment.
  constexpr std::size_t kMaximumOutputSegments = 1'000'000;
  bool over_budget = false;
  Point current{};
  Point contour_start{};
  bool has_current = false;
  const double turn = (bend.kind == DeformerKind::bend || bend.kind == DeformerKind::twist)
      ? std::abs(bend.strength) * std::numbers::pi / 180.0
      : 2.0 * std::numbers::pi * bend.frequency;
  // `turn` spans the whole scope (the axis extent; the cage radius for Twist). A source
  // segment turns by at most its share of it, so dense input is not split by the full turn.
  // Radial Wave cycles span the cage radius; Angular cycles wrap around the center,
  // measured on the circle at a quarter of that radius.
  const double cage_radius = std::hypot(scope_bounds.width, scope_bounds.height) * 0.5;
  const bool radial_wave = bend.kind == DeformerKind::wave &&
      bend.space_mode == DeformerSpaceMode::radial;
  const bool angular_wave = bend.kind == DeformerKind::wave &&
      bend.space_mode == DeformerSpaceMode::angular;
  const double turn_reach = bend.kind == DeformerKind::twist || radial_wave ? cage_radius
      : angular_wave ? std::numbers::pi * cage_radius * 0.5 : std::abs(extent);
  const auto segment_turn = [&](std::initializer_list<Point> points) {
    double reach = 0.0;
    for (auto point = points.begin(); std::next(point) != points.end(); ++point)
      reach += std::hypot(std::next(point)->x - point->x, std::next(point)->y - point->y);
    return turn_reach > 0.0 && is_finite(reach) ? turn * std::min(1.0, reach / turn_reach) : turn;
  };

  auto emit_line = [&](Point point) {
    if (!finite_point(point)) {
      failed = true;
      return;
    }
    if (result.subdivided_segments >= kMaximumOutputSegments) {
      failed = over_budget = true;
      return;
    }
    output->elements.push_back({PathVerb::line, {point, {}, {}}});
    include_point(bounds, first_bound, point);
    ++result.subdivided_segments;
  };
  auto flatten = [&](const auto& source, double angular_turn) {
    auto recurse = [&](auto&& self, double t0, Point p0, double t1, Point p1,
                       unsigned depth) -> void {
      if (failed) return;
      constexpr unsigned kMaximumDepth = 20;
      const double span = t1 - t0;
      const double q1t = t0 + span * 0.25;
      const double midt = t0 + span * 0.5;
      const double q3t = t0 + span * 0.75;
      const Point q1 = map_point(source(q1t), q1t);
      const Point mid = map_point(source(midt), midt);
      const Point q3 = map_point(source(q3t), q3t);
      if (!finite_point(q1) || !finite_point(mid) || !finite_point(q3)) {
        failed = true;
        return;
      }
      const double deviation = std::max({point_line_distance(q1, p0, p1),
          point_line_distance(mid, p0, p1), point_line_distance(q3, p0, p1)});
      const bool angular_split = angular_turn * span > std::numbers::pi / 8.0;
      if (depth < kMaximumDepth && (deviation > tolerance || angular_split)) {
        self(self, t0, p0, midt, mid, depth + 1);
        self(self, midt, mid, t1, p1, depth + 1);
      } else {
        if (depth == kMaximumDepth && deviation > tolerance * 1.01) failed = true;
        else emit_line(p1);
      }
    };
    const Point start = map_point(source(0.0), 0.0);
    const Point end = map_point(source(1.0), 1.0);
    if (!finite_point(start) || !finite_point(end)) {
      failed = true;
      return;
    }
    recurse(recurse, 0.0, start, 1.0, end, 0);
  };
  const auto flatten_line = [&](Point start, Point end) {
    if (uniform_bend && uniform_map.line_within_tolerance(start, end, tolerance))
      emit_line(uniform_map(end));
    else flatten([=](double t) { return lerp(start, end, t); },
        uniform_bend ? uniform_map.line_turn(start, end) : segment_turn({start, end}));
  };

  // Batch segment and contour provenance between span boundaries. Point sets
  // also end the run after each source element to retain every original anchor.
  const auto next_boundary = [&](std::size_t index) {
    auto next = input->elements.size();
    const auto visit = [&](const auto& span) {
      if (span.first > index) next = std::min(next, span.first);
      if (span.end > index) next = std::min(next, span.end);
    };
    for (const auto& span : input->contour_sources) visit(span);
    for (const auto& span : input->selections) {
      visit(span);
      if (selection_marks_points(span.selection.key) &&
          index >= span.first && index < span.end) {
        next = std::min(next, index + 1);
      }
    }
    return next;
  };
  std::size_t provenance_element{}, provenance_first{}, boundary = next_boundary(0);
  for (std::size_t element_index = 0; element_index < input->elements.size(); ++element_index) {
    if (element_index == boundary) {
      inherit_selection(*input, provenance_element, *output, provenance_first);
      provenance_element = element_index; provenance_first = output->elements.size();
      boundary = next_boundary(element_index);
    }
    const auto& element = input->elements[element_index];
    if (!uniform_bend) field_influence.element(element_index);
    if (failed) break;
    if (element.verb == PathVerb::move) {
      current = contour_start = source_point(element.points[0]);
      has_current = true;
      const Point moved = map_point(current);
      if (!finite_point(moved)) { failed = true; break; }
      output->elements.push_back({PathVerb::move, {moved, {}, {}}});
      include_point(bounds, first_bound, moved);
    } else if (element.verb == PathVerb::line && has_current) {
      const Point start = current, end = source_point(element.points[0]);
      flatten_line(start, end);
      current = end;
    } else if (element.verb == PathVerb::quadratic && has_current) {
      const Point start = current, control = source_point(element.points[0]);
      const Point end = source_point(element.points[1]);
      flatten([=](double t) { return quadratic(start, control, end, t); }, segment_turn({start, control, end}));
      current = end;
    } else if (element.verb == PathVerb::cubic && has_current) {
      const Point start = current, first = source_point(element.points[0]);
      const Point second = source_point(element.points[1]);
      const Point end = source_point(element.points[2]);
      flatten([=](double t) { return cubic_point(start, first, second, end, t); },
              segment_turn({start, first, second, end}));
      current = end;
    } else if (element.verb == PathVerb::close && has_current) {
      if (current != contour_start) {
        const Point start = current, end = contour_start;
        flatten_line(start, end);
      }
      output->elements.push_back({PathVerb::close, {}});
      current = contour_start;
    }
  }
  inherit_selection(*input, provenance_element, work, provenance_first);
  scratch.elements = std::move(work.elements);
  if (failed) {
    result.warning = std::string(deformer_kind_name(bend.kind)) + (over_budget
        ? " output exceeds 1,000,000 segments; input is passed through"
        : " numerical evaluation failed; input is passed through");
    result.subdivided_segments = 0;
    return passthrough();
  }
  const auto& emitted = scratch.elements;
  auto published = uniform_bend ? geometry_detail::acquire_bend_path(emitted.size())
                                : std::make_shared<CanonicalPath>();
  if (published->elements.capacity() < emitted.size()) {
    published->elements = {};
    published->elements.reserve(geometry_detail::bend_capacity_class(emitted.size()));
  }
  published->elements.assign(emitted.begin(), emitted.end());
  published->fill_rule = input->fill_rule;
  published->selections = std::move(work.selections);
  published->contour_sources = std::move(work.contour_sources);
  published->bounds = first_bound ? Rect{} : bounds;
  result.path = std::move(published);
  return result;
}

}  // namespace vecto::core
