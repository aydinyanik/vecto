#pragma once
#include "vecto/core/rect_geometry.hpp"

namespace vecto::core {
struct EvaluatedEffect;
[[nodiscard]] Rect swirl_effect_bounds(Rect input, const EvaluatedEffect&, AffineTransform) noexcept;
} // namespace vecto::core
