#pragma once

#include "fit_curve_envelope.hpp"
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
struct FitCurvePlan final {
  std::shared_ptr<const fit_detail::Envelope> envelope;
  std::vector<fit_detail::SurfacePatch> patches;
  std::array<double,16> preservation{};
  std::optional<std::string> warning;
  [[nodiscard]] fit_detail::SurfaceSample sample(Point point) const noexcept;
};
// Evaluator-owned, bounded to eight maps and sixteen MiB. Strength reuses the
// prepared envelope; preservation changes reuse its four boundary sections.
struct FitCurveCache final {
  std::vector<std::shared_ptr<const FitCurvePlan>> plans;
};
[[nodiscard]] std::shared_ptr<const FitCurvePlan> prepare_fit_curve(
    const BendIntent& intent,Rect cage,const BendEvaluationContext& context);
[[nodiscard]] DeformerPointMapResult fit_curve_point(
    Point point,const BendIntent& intent,const BendEvaluationContext& context) noexcept;
[[nodiscard]] bool fit_curve_contains(Rect cage,Rect bounds) noexcept;
[[nodiscard]] Rect fit_curve_source_bounds(const CanonicalPath& path) noexcept;
[[nodiscard]] BendEvaluationResult evaluate_fit_curve_path(
    const std::shared_ptr<const CanonicalPath>& input,const BendIntent& intent,
    Rect cage,const BendEvaluationContext& context);
} // namespace vecto::core
