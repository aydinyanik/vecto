#pragma once
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
// Consume the picked branch's canonical output in world space, before ancestor modifiers.
EvalContext::Curves curve_reference_resolver(GeometryReferenceResolver);
std::shared_ptr<const CanonicalPath> evaluated_curve_reference(const EvalContext&, const Document&,
    const Uuid&, AffineTransform world_to_local = {}, EvaluationQuality = EvaluationQuality::preview);
// The curve a Path Field reads from its source: a 3D Spline gives its flattened curve (local Z
// ignored), which no other reader of evaluated_curve_reference receives.
std::shared_ptr<const CanonicalPath> path_field_curve_reference(const EvalContext&, const Document&,
    const Uuid&, AffineTransform world_to_local = {}, EvaluationQuality = EvaluationQuality::preview);
// The picked branch as separate world-space paths, each keeping its own fill rule (the
// Curvature Field's coverage union needs every region's own rule).
EvalContext::Regions region_reference_resolver(GeometryReferenceResolver);
std::shared_ptr<const std::vector<std::shared_ptr<const CanonicalPath>>> evaluated_region_references(
    const EvalContext&, const Document&, const Uuid&, EvaluationQuality = EvaluationQuality::preview);
} // namespace vecto::core
