#pragma once

#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkRefCnt.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <optional>

class SkImage;
class SkSurface;

namespace vecto::core {
struct EvaluatedScene;
struct DrawItem;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {

// One replayed frame of a Reaction Diffusion simulation. The grid is fixed to the
// owner's local units (a moving object carries its pattern) and aligned to the
// cell lattice, so the seed jitter never changes when the grid grows.
struct ReactionDiffusionState final {
  sk_sp<SkImage> source;   // premultiplied source capture on the grid
  sk_sp<SkImage> state;    // A and B, each as hi + lo / 1024 in two F16 channels
  sk_sp<SkImage> pigment;  // straight source color carried along the growth (alpha 1 where set)
  core::Rect bounds;       // owner-local, cell-aligned
  double scale{1};         // grid cells per owner-local unit
  double steps{};          // simulation steps completed
  bool partial{};          // stopped at a live-draw deadline before this frame's steps
};

struct ReactionDiffusionSurfaces final {
  std::array<sk_sp<SkSurface>, 2> state, pigment;
  std::array<sk_sp<SkSurface>, 2> parameters;
  sk_sp<SkSurface> seed, fence;
};

// Owner-local grid bounds and density for this frame. False when the owner is singular.
[[nodiscard]] bool plan_reaction_diffusion(const core::EvaluatedEffect::DatamoshFrame&,
    const ReactionDiffusionState* previous, ReactionDiffusionState& current);

// The transform from the owner's world space to grid pixels, for capturing the source.
[[nodiscard]] std::optional<core::AffineTransform> reaction_diffusion_capture_transform(
    const core::EvaluatedEffect::DatamoshFrame&, const ReactionDiffusionState& current);

// Live stepping: a fixed number of steps this frame instead of an Evolution target.
// A Speed Field slows cells by its ratio to the largest Speed.
struct ReactionDiffusionLiveSteps final {
  int count{};
  double speed_max{1};
  // Shape seeds: the simulation clock slows to a stop this many grid cells from the
  // source outline, so the front freezes where it is instead of meeting a wall.
  double spread_cells{};
};

// Advances `previous` (or a fresh seed) to this frame's Evolution, or by `live` steps.
// `current.source` must already hold the grid capture. With a deadline the steps may
// stop early; `current.partial` then marks a state the next draw continues from.
[[nodiscard]] bool step_reaction_diffusion(SkSurface& destination,
    const core::EvaluatedEffect::DatamoshFrame&, ReactionDiffusionState& current,
    const ReactionDiffusionState* previous, ReactionDiffusionSurfaces&,
    std::optional<std::chrono::steady_clock::time_point> deadline, SceneDrawMetrics&,
    std::optional<ReactionDiffusionLiveSteps> live = std::nullopt);

// Draws the FX raster (`bounds`, owner-local, at `raster_scale`) from a simulated state.
// A replayed grid lies in the simulation's owner frame; `owner_local` grids (Live) share
// the FX raster's own owner-local frame.
[[nodiscard]] bool draw_reaction_diffusion_output(SkSurface& destination,
    const core::EvaluatedEffect&, const sk_sp<SkImage>& input, core::Rect bounds,
    double raster_scale, const ReactionDiffusionState&, SceneDrawMetrics&, bool owner_local = false);

[[nodiscard]] std::size_t reaction_diffusion_state_bytes(const ReactionDiffusionState&);

// Live Spread, shared by the grid simulations: the local clock rate on `grid`, 1 inside the
// source and falling to 0 at `spread_cells` from its outline (with a slow wobble, so the
// limit never reads as an offset copy of the outline). Null when it cannot be drawn.
[[nodiscard]] sk_sp<SkImage> simulation_spread_fence(SkSurface& destination, const ReactionDiffusionState& grid,
    double spread_cells, double fade_cells, sk_sp<SkSurface>& target, SceneDrawMetrics&);

// Live mode: the canvas advances a running simulation in real time and keeps
// redrawing; other renders show the frozen capture or a fresh growth to Evolution.
[[nodiscard]] bool draw_reaction_diffusion_live(SkSurface& destination, const core::DrawItem&,
    const core::EvaluatedEffect&, const sk_sp<SkImage>& input, core::Rect bounds, double raster_scale,
    SceneDrawMetrics&);

// A Live simulation still advancing on the canvas (not a Still frozen capture). Its frames
// change with every canvas draw, so no cache may keep or serve them.
[[nodiscard]] bool reaction_diffusion_running_live(const core::EvaluatedEffect&);
[[nodiscard]] bool reaction_diffusion_running_live(const core::EvaluatedScene&);

} // namespace detail
} // namespace vecto::renderer
