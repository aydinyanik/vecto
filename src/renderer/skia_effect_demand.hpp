#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/effect_types.hpp"

#include <optional>
#include <vector>

namespace vecto::core { struct DrawItem; struct EvaluatedStyleProgram; }

namespace vecto::renderer::detail {
// These color stages sample only the current pixel, without a spatial kernel.
[[nodiscard]] bool pointwise_color_effect(core::EffectType type) noexcept;
// The owner-space part of an item's FX raster that `visible` depends on (its region of
// interest). Every Style's FX are walked backwards from the visible region: per-pixel
// color FX need the same region, blurs pad it by their reach and Transform FX map it
// through their inverse; Accumulate passes chain and Keep All unites them. Regions stay
// exact parallelograms through Transform FX, so repeated rotations never box an earlier
// box. `texel` is one raster texel in owner units (resampling reach). nullopt when a
// stage's sampling is not modeled; the caller then keeps its visible window.
[[nodiscard]] std::optional<core::Rect> effect_demand_bounds(const core::DrawItem& item, core::Rect visible,
                                                             double texel);
// Whether effect_demand_bounds models every stage of `styles`. A stack it does not model is
// rendered for the whole visible window of each canvas that draws it.
[[nodiscard]] bool effect_demand_modeled(const std::vector<core::EvaluatedStyleProgram>& styles);
} // namespace vecto::renderer::detail
