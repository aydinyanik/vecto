#pragma once

#include "vecto/geometry/generate.hpp"

#include <cstddef>
#include <vector>

namespace vecto::geometry {

// Interpolate: rebuilds every input contour through its anchors with the kind's
// Mode, Tension and Strength (core::CurveInterpolation), reading Tension and
// Strength Fields at each anchor.
[[nodiscard]] GenerateResult evaluate_interpolate(const std::vector<core::CanonicalPath>& input,
                                                  const core::GenerateModifierIntent& intent,
                                                  std::size_t max_output_segments,
                                                  const GenerateEvaluationContext& context);

// Resampler, Subdivide and Segmentize: the kinds whose Interpolation rebuilds their output.
[[nodiscard]] bool generate_kind_interpolates(core::GenerateModifierKind kind) noexcept;

// Rebuilds the primary output of those kinds through its anchors with their
// Interpolation; Keep leaves the result as it is. Past the output budget the
// result overflows, as the operation itself would.
void interpolate_generate_result(GenerateResult& result, const core::GenerateModifierIntent& intent,
                                 std::size_t max_output_segments, const GenerateEvaluationContext& context);

}  // namespace vecto::geometry
