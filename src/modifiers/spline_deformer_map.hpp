#pragma once

#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/path_gradient.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {

// Evaluated modifier-local references, shared by geometry and material mapping.
struct SplineDeformerPlan final {
  geometry::ArcLengthTable spline;
  geometry::ArcLengthTable rail;
};

inline std::shared_ptr<const SplineDeformerPlan> prepare_spline_deformer(
    const BendEvaluationContext& context) {
  auto plan = std::make_shared<SplineDeformerPlan>();
  if (context.spline_path)
    plan->spline = geometry::build_arc_length_table(*context.spline_path, EvaluationQuality::final);
  if (context.rail_path)
    plan->rail = geometry::build_arc_length_table(*context.rail_path, EvaluationQuality::final);
  return plan;
}

inline double spline_parameter(double u, const BendIntent& intent, Rect scope,
                               const geometry::ArcLengthTable& reference) noexcept {
  if (intent.spline_reverse) u = 1.0 - u;
  const double span = intent.spline_fit == SplineFitMode::keep_size
      ? scope.width / reference.contours.front().length : intent.end - intent.start;
  return intent.start + span * u + intent.spline_offset;
}

struct SplineDeformerSample final { Point point, tangent; };

inline SplineDeformerSample sample_spline_reference(const geometry::ArcLengthTable& table,
    double parameter, SplineBoundaryMode boundary) noexcept {
  const double bounded = std::clamp(parameter, 0.0, 1.0);
  const auto coordinate = geometry::path_coordinate_at(table, 0, bounded);
  const auto tangent = geometry::path_tangent_at(table, coordinate);
  const double overflow = boundary == SplineBoundaryMode::extend
      ? (parameter - bounded) * table.contours.front().length : 0.0;
  return {{coordinate.point.x + tangent.x * overflow, coordinate.point.y + tangent.y * overflow}, tangent};
}

inline Point map_spline_deformer(Point point, const BendIntent& intent, Rect scope,
                                const SplineDeformerPlan& plan) noexcept {
  if (plan.spline.contours.empty() || plan.spline.contours.front().length <= 1e-12 ||
      scope.width <= 1e-12) return point;
  double u = (point.x - scope.x) / scope.width;
  const double parameter = spline_parameter(u, intent, scope, plan.spline);
  if (intent.spline_reverse) u = 1.0 - u;
  const auto coordinate = sample_spline_reference(plan.spline, parameter, intent.spline_boundary);
  const auto tangent = coordinate.tangent;
  const Point normal{-tangent.y, tangent.x};
  const double baseline = scope.y + scope.height * (intent.spline_align_baseline ? 1.0 : 0.5);
  const double transverse = point.y - baseline;
  Point offset = intent.spline_orient ? Point{normal.x * transverse, normal.y * transverse}
                                    : Point{0.0, transverse};
  const double source_height = baseline - scope.y;
  if (intent.spline_stretch_to_rail && source_height > 1e-12 &&
      !plan.rail.contours.empty() && plan.rail.contours.front().length > 1e-12) {
    const double rail_parameter = spline_parameter((point.x - scope.x) / scope.width, intent, scope, plan.rail);
    const auto rail = sample_spline_reference(plan.rail, rail_parameter, intent.spline_boundary).point;
    // Use the actual guide-to-rail vector: the source top reaches the rail,
    // including where the rail is oblique to the guide's normal.
    const double fraction = -transverse / source_height;
    offset = {(rail.x - coordinate.point.x) * fraction,
              (rail.y - coordinate.point.y) * fraction};
  }
  const double scale = intent.spline_scale *
      evaluate_spline_profile(intent.spline_scale_profile, std::clamp(u, 0.0, 1.0)).value_or(1.0);
  const double angle = intent.spline_rotation *
      evaluate_spline_profile(intent.spline_rotation_profile, std::clamp(u, 0.0, 1.0)).value_or(1.0) *
      std::numbers::pi / 180.0;
  const double c = std::cos(angle), s = std::sin(angle);
  return {coordinate.point.x + scale * (offset.x * c - offset.y * s) - normal.x * intent.spline_normal_offset,
          coordinate.point.y + scale * (offset.x * s + offset.y * c) - normal.y * intent.spline_normal_offset};
}

} // namespace vecto::core
