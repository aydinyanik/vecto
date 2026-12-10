#pragma once

#include "skia_lenia_crowding.hpp"
#include "skia_reaction_diffusion.hpp"

#include <array>

namespace vecto::renderer::detail {

// Lenia shares Reaction Diffusion's grid state (ReactionDiffusionState): `state` holds A
// and the last potential U as hi + lo / 1024 pairs, `pigment` the carried source color.
// The grid is owner-local with kLeniaKernelRadius / Scale cells per unit, so creatures keep their size.
struct LeniaSurfaces final {
  std::array<sk_sp<SkSurface>, 2> state, pigment;
  std::array<sk_sp<SkSurface>, 6> parameters;
  sk_sp<SkSurface> fence;
  LeniaCrowdingSurfaces crowding;
};

// Owner-local grid bounds and density for this frame. False when the owner is singular.
[[nodiscard]] bool plan_lenia(const core::EvaluatedEffect::DatamoshFrame&,
    const ReactionDiffusionState* previous, ReactionDiffusionState& current);

// Advances `previous` (or a fresh seed) to this frame's Evolution, or by `live` steps.
// `current.source` must already hold the grid capture.
[[nodiscard]] bool step_lenia(SkSurface& destination, const core::EvaluatedEffect::DatamoshFrame&,
    ReactionDiffusionState& current, const ReactionDiffusionState* previous, LeniaSurfaces&,
    std::optional<std::chrono::steady_clock::time_point> deadline, SceneDrawMetrics&,
    std::optional<ReactionDiffusionLiveSteps> live = std::nullopt);

// Draws the FX raster through the Color Map (or the carried Source Colors).
[[nodiscard]] bool draw_lenia_output(SkSurface& destination, const core::EvaluatedEffect&,
    const sk_sp<SkImage>& input, core::Rect bounds, double raster_scale, const ReactionDiffusionState&,
    SceneDrawMetrics&, bool owner_local = false);

} // namespace vecto::renderer::detail
