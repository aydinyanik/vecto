#pragma once

#include "vecto/geometry/generate.hpp"

namespace vecto::geometry {

// Path Outline of one source: its occupied region offset (Contour), banded
// (Outline) or a separated centerline band. Spatial Width/Offset Fields are read
// along every contour and expanded with a variable-width polyline stroke.
// A filled source's region grown by a positive distance or shrunk by a negative one, as
// clean outlines from a stroke and one Boolean. `distance_at` (Fields) varies it per point.
// Path Offset of closed sources and Path Outline's Contour mode share it. `refine` splits
// edges where `distance_at` varies (Smooth); without it only the outline's points read it.
// `distance_at` receives the point's CurveSite on `source` when the offset follows
// `source`'s own contours (`by_source`: Fields reading element membership), else null.
using OutlineDistanceAt = std::function<double(core::Point, const CurveSite*)>;
[[nodiscard]] std::optional<core::CanonicalPath> offset_filled_region(const core::CanonicalPath& source,
    core::GenerateLineJoin join, double distance, core::EvaluationQuality quality,
    const OutlineDistanceAt& distance_at = {}, bool refine = true, bool by_source = false);

[[nodiscard]] std::optional<core::CanonicalPath> evaluate_path_outline(
    const core::CanonicalPath& source, const core::GenerateModifierIntent& intent,
    const GenerateEvaluationContext& context);

}  // namespace vecto::geometry
