#pragma once
#include "vecto/core/paint_layer.hpp"

#include <atomic>
#include <cstdint>
#include <memory>

namespace vecto::core {

// How a Liquify dab moves paint. Forward Warp and Push Left follow the brush's
// travel; the others work while the brush rests on the canvas too.
enum class PaintLiquifyTool : std::uint8_t { forward_warp, reconstruct, twirl, pucker, bloat, push_left };

[[nodiscard]] constexpr bool paint_liquify_follows_travel(PaintLiquifyTool tool) noexcept {
  return tool == PaintLiquifyTool::forward_warp || tool == PaintLiquifyTool::push_left;
}

// How far one dab of a tool that does not follow travel acts at full coverage.
inline constexpr float kPaintLiquifyPuckerRate = .03F;       // of the distance to the dab's center
inline constexpr float kPaintLiquifyTwirlRate = .08F;        // radians
inline constexpr float kPaintLiquifyReconstructRate = .12F;  // of the remaining displacement

// How far outside its rect a dab can read: its largest displacement, plus the
// neighbours that resampling touches.
[[nodiscard]] inline std::int64_t paint_liquify_reach(double radius_px, double travel_px) noexcept {
  return static_cast<std::int64_t>(radius_px * .1 + travel_px) + 3;
}

// A Liquify session: every stroke on one layer resamples the layer's pixels from
// when the session began, through one displacement field that the strokes keep
// adding to. Warping a warp therefore never softens the picture, and Reconstruct
// can return all the way to the original. Held by the caller across strokes while
// the layer's pixels stay what the last stroke left; a stroke uses it from one
// worker at a time.
struct PaintLiquifySession final {
  PaintTileMap origin;
  std::shared_ptr<void> gpu_field;  // the renderer's textures; null until the first dab
  std::atomic<bool> gpu_failed{};   // the GPU could not run a dab, so the stroke stopped warping
};

}  // namespace vecto::core
