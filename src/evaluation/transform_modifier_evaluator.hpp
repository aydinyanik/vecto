#pragma once

#include "vecto/core/evaluator.hpp"

#include <optional>
#include <span>
#include <vector>

namespace vecto::core {
// Moves, rotates and scales the input items as one piece (TransformModifierIntent) in
// modifier-local space, keeping their geometry, appearance and media intact. Fields on its
// parameters sample once at the pivot, so a Repeat Iteration Index Field varies it per iteration.
[[nodiscard]] std::vector<DrawItem> apply_transform_modifier(const EvalContext& eval, const Document& document,
    const GenerateModifierIntent& generate, AffineTransform generate_matrix, std::vector<DrawItem> items,
    bool output_paint_visible, std::optional<EvaluationWarning>& nonfatal_warning);
// Path-level Transform shared by the hierarchy and the graph Modifier node: the center of
// the union of the inputs' modifier-local bounds, and the modifier-local map pivoting about
// that center plus the pivot offset (or the fixed Pivot point).
[[nodiscard]] Point transform_modifier_center(std::span<const Rect> boxes) noexcept;
[[nodiscard]] Point transform_modifier_pivot(const TransformModifierIntent& t, Point center) noexcept;
[[nodiscard]] AffineTransform transform_modifier_matrix(const TransformModifierIntent& t, Point center) noexcept;
// Whether Per Point layers bend its input, so its Input reads points rather than contours.
[[nodiscard]] bool transform_modifier_per_point(const GenerateModifierIntent& generate) noexcept;
}  // namespace vecto::core
