#pragma once
#include "vecto/core/document_value_types.hpp"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSamplingOptions.h"
#include <cstddef>
#include <cstdint>
#include <vector>
class SkCanvas;
class SkShader;
class SkImage;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct DrawItem; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer { struct SceneDrawMetrics; }
namespace vecto::renderer::detail {
// One effect-stage raster: owner-local `bounds` at `scale` pixels per unit, `width` x `height`.
struct EffectRaster final {
  core::Rect bounds;
  double scale{1};
  int width{1}, height{1};
};
// The warp of `input` (held in raster `from`) into raster `to` (docs/features/motion-tracking.md
// 8.1): the shared stage passes one raster for both, a dedicated input raster differs from `to`.
[[nodiscard]] sk_sp<SkShader> corner_pin_shader(const core::EvaluatedEffect&, const EffectRaster& to, const EffectRaster& from,
    core::Rect source, const sk_sp<SkImage>& input, SkSamplingOptions = SkSamplingOptions(SkFilterMode::kLinear));

// Vector sharpness (8.1 Decision). Each top-level Corner Pin of an item reads a dedicated input
// raster that covers only its incoming rectangle, at the output scale times the homography
// magnification of this pin and every later one (chained pins compose), so the upstream (a pinned
// vector, raster or effect chain) renders at the density the warp needs and is never upsampled
// within the budget. The output stays at the device scale, so later effects and cached frames cost
// no more than without the pin. Budgets bound each input raster: interactive/preview drawing keeps
// deep zoom responsive, Final (export) affords more; the effect dimension cap applies after both.
inline constexpr double kCornerPinInputBudget = 4. * 1024 * 1024;   // pixels, preview/interactive
inline constexpr double kCornerPinFinalBudget = 16. * 1024 * 1024;  // pixels, Final quality
struct CornerPinRasters final {
  std::vector<core::Uuid> pins;        // the item's active top-level Corner Pins in stage order
  std::vector<EffectRaster> rasters;   // rasters[k]: the raster pin k reads; rasters.back(): the output
  std::size_t next{};                  // the next pin the stage loop runs
  [[nodiscard]] bool active() const noexcept { return !pins.empty(); }
};
// Whether the item's pins can read dedicated input rasters: the program has no FX groups or masks
// (their stages share one raster geometry), every pin blends normally, no stage reads the backdrop
// and no input is inspected. `shared_only` marks tiles, batches and source grids.
[[nodiscard]] bool corner_pin_input_rasters_apply(const core::DrawItem&, bool shared_only) noexcept;
// The plan for `output` (the stage's final raster): empty when no pin applies.
[[nodiscard]] CornerPinRasters corner_pin_rasters(const core::DrawItem&, const EffectRaster& output, core::EvaluationQuality,
                                                  int maximum_dimension, SceneDrawMetrics&);
// Runs the plan's next pin: warps `input` (its raster) into a new surface of the following
// raster, with the pin's Strength and Opacity (mixed with the input resampled there). The far side
// of a steep pin minifies the dense input, so it samples mipmapped. Empty when no surface exists.
[[nodiscard]] sk_sp<SkSurface> draw_corner_pin_input_stage(SkCanvas& target, CornerPinRasters&, const core::EvaluatedEffect&,
                                                           const sk_sp<SkImage>& input, SceneDrawMetrics&);

// The shared-raster fallback (FX groups, masks, tiles, inspection): the effect raster scale for an
// item over `bounds` is `scale` times its pins' composed magnification, while that raster stays
// within kCornerPinRasterBudget pixels (never below `scale`; the dimension cap applies after).
inline constexpr double kCornerPinRasterBudget = 1024. * 1024;
[[nodiscard]] double corner_pin_raster_scale(const core::DrawItem&, core::Rect bounds, double scale);
}
