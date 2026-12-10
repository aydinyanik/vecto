#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkMatrix;
class SkShader;
class SkSurface;
namespace vecto::core {
struct EvaluatedEffect;
struct EvaluatedLensFlare;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Bright Spots (LF-4b): the spots of the FX input found on the GPU, one texel per
// analysis cell (the flare's light index), sampled by the flare's spots pass at
// (light + 0.5, 0.5). Nothing is read back for rendering.
//   state      (offset x, offset y, size, weight): the spot's offset from its cell
//              centre in artboard units, its Size by Area factor and its weight 0..1
//              (0: no light in the cell)
//   color      (light colour x brightness gain, full): Light Color mixed towards the
//              spot's colour by Color From Image, scaled by Intensity from Brightness;
//              full = 0 for a light Fast draws as its disc and Glow only
//   visibility (V, centroid) per light when an occluder reaches the frame, else null
struct LensFlareSpotShaders final {
  sk_sp<SkShader> state, color, visibility;
};
// Detects the spots of `input` (stage pixels; `to_pixels` maps artboard units to them)
// and starts the compact asynchronous report for the canvas markers and describe
// (application::LensFlareSpotReports). False when a surface is unavailable.
[[nodiscard]] bool detect_lens_flare_spots(SkSurface&, const core::EvaluatedEffect&, const core::EvaluatedLensFlare&,
    const SkMatrix& to_pixels, const sk_sp<SkImage>& input, LensFlareSpotShaders&, SceneDrawMetrics&);
} // namespace detail
} // namespace vecto::renderer
