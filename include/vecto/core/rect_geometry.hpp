#pragma once
// Rectangles and transforms over document value types: bounds of transformed
// rectangles and the rounded-rectangle path. Shared by the document (world matrices,
// attachments) and evaluation.
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/document_intents.hpp"

#include <optional>

namespace vecto::core {

[[nodiscard]] CanonicalPath make_rounded_rectangle_path(double width, double height,
                                                         double radius);
[[nodiscard]] Rect transformed_bounds(Rect local, const TransformIntent& transform) noexcept;
[[nodiscard]] Rect transformed_bounds(Rect local, AffineTransform transform) noexcept;
[[nodiscard]] std::optional<Point> inverse_transformed_point(
    Point world, const TransformIntent& transform) noexcept;
[[nodiscard]] Rect transformed_bounds(Rect local, const TransformIntent& child,
                                      const TransformIntent& parent) noexcept;
[[nodiscard]] Rect padded(Rect bounds, double amount) noexcept;
[[nodiscard]] Rect united(Rect left, Rect right) noexcept;
[[nodiscard]] double area(Rect bounds) noexcept;

}  // namespace vecto::core
