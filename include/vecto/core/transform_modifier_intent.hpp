#pragma once

#include "vecto/core/repeat_intent.hpp"

#include <cmath>

namespace vecto::core {
// The Transform modifier moves, rotates and scales its input as one piece in modifier-local
// space, like the Transform FX does with pixels. Bounds Center pivots about the input's bounds
// center plus the Pivot offset; Fixed pivots about the Pivot point itself, so the pivot stays
// put while the input changes. Linked scale uses X for both axes, retaining authored Y.
enum class TransformModifierPivot : std::uint8_t { bounds_center, fixed };
inline constexpr std::array<std::string_view, 2> kTransformModifierPivots{"bounds-center", "fixed"};
inline std::string_view transform_modifier_pivot_name(TransformModifierPivot v) {
  return repeat_choice_name(std::uint8_t(v), kTransformModifierPivots);
}
inline auto parse_transform_modifier_pivot(std::string_view v) {
  return repeat_choice<TransformModifierPivot>(v, kTransformModifierPivots);
}

// X(member, label, minimum, maximum, default)
#define VECTO_TRANSFORM_MODIFIER_NUMBERS(X)        \
  X(position_x, "Position X", -1.e6, 1.e6, 0.0)    \
  X(position_y, "Position Y", -1.e6, 1.e6, 0.0)    \
  X(rotation, "Rotation", -3600.0, 3600.0, 0.0)    \
  X(scale_x, "Scale X", -100.0, 100.0, 1.0)        \
  X(scale_y, "Scale Y", -100.0, 100.0, 1.0)        \
  X(pivot_x, "Pivot X", -1.e6, 1.e6, 0.0)          \
  X(pivot_y, "Pivot Y", -1.e6, 1.e6, 0.0)

struct TransformModifierIntent final {
#define VECTO_TRANSFORM_MODIFIER_MEMBER(M, L, LOW, HIGH, D) double M{D};
  VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_MEMBER)
#undef VECTO_TRANSFORM_MODIFIER_MEMBER
  bool uniform_scale{true};
  TransformModifierPivot pivot_mode{TransformModifierPivot::bounds_center};
  friend bool operator==(const TransformModifierIntent&, const TransformModifierIntent&) = default;
};

inline bool valid_transform_modifier(const TransformModifierIntent& value) noexcept {
#define VECTO_TRANSFORM_MODIFIER_VALID(M, L, LOW, HIGH, D) \
  if (!std::isfinite(value.M) || value.M < (LOW) || value.M > (HIGH)) return false;
  VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_VALID)
#undef VECTO_TRANSFORM_MODIFIER_VALID
  return !transform_modifier_pivot_name(value.pivot_mode).empty();
}
}  // namespace vecto::core
