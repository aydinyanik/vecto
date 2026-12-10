#pragma once

#include "vecto/core/transform_prefix.hpp"

#include <algorithm>

namespace vecto::core::detail {

// Authored TransformIntent validity shared by every document mutation path and
// whole-document validation: valid prefixes plus finite TRS, affine and
// animation-space coefficients.
[[nodiscard]] inline bool finite_transform(const TransformIntent& value) noexcept {
  const auto finite_components = [](const auto& components) {
    return std::ranges::all_of(components, [](double component) { return is_finite(component); });
  };
  return valid_spatial(value.spatial) && valid_transform_prefixes(value) && is_finite(value.position.x) &&
         is_finite(value.position.y) && is_finite(value.rotation) &&
         is_finite(value.scale.x) && is_finite(value.scale.y) &&
         is_finite(value.origin.x) && is_finite(value.origin.y) &&
         (!value.affine || finite_components(*value.affine)) &&
         (!value.animation_space || finite_components(*value.animation_space));
}

// Stricter form kept for Boolean, Generate/modifier, Bend and Blend nodes,
// which additionally reject a zero scale axis.
[[nodiscard]] inline bool finite_invertible_transform(const TransformIntent& value) noexcept {
  return finite_transform(value) && value.scale.x != 0.0 && value.scale.y != 0.0;
}

} // namespace vecto::core::detail
