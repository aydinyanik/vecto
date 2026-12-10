#pragma once
#include "vecto/core/blend_mode.hpp"
#include "include/effects/SkRuntimeEffect.h"

namespace vecto::renderer::paint_mix {

// The wet-mixing passes of one dab (core feedback_dab, run on GPU textures).
// Coordinates are window pixels: window pixel (0, 0) is the dab rect's first
// layer pixel. Children are raw, nearest-sampled 16-bit images.
struct Programs final {
  sk_sp<SkRuntimeEffect> seen;          // the layer over the backdrop (Sample All Layers)
  sk_sp<SkRuntimeEffect> held;          // Smear: the carried paint shifted along, else the canvas
  sk_sp<SkRuntimeEffect> pickup;        // Smear: the carried paint after picking up the canvas
  sk_sp<SkRuntimeEffect> paint;         // the dab's deposit, solved back to the layer
  sk_sp<SkRuntimeEffect> smudge;        // Smudge: the canvas moved one step along with the brush
  sk_sp<SkRuntimeEffect> liquify_field;   // Liquify: one dab added to the displacement field
  sk_sp<SkRuntimeEffect> liquify_result;  // Liquify: the session's origin resampled through the field
  sk_sp<SkRuntimeEffect> blur_down;     // Mix Blur: averages the carried paint onto the coarse grid
  sk_sp<SkRuntimeEffect> blur_box;      // Mix Blur: three box passes along a direction
  sk_sp<SkRuntimeEffect> coverage_luminance;  // the dab's coverage beside the pooled paint's luminance
  sk_sp<SkRuntimeEffect> reduce_first;  // pigment pooling of 4 x 4 pixel blocks
  sk_sp<SkRuntimeEffect> reduce_next;   // pooling of 8 x 8 partial blocks
  sk_sp<SkRuntimeEffect> reduce_color;  // the pooled color (paint_pigment::Average::color) and uniformity, 2 x 1
  sk_sp<SkRuntimeEffect> mix;           // one pigment mix of two images
  sk_sp<SkRuntimeEffect> publish;       // a tile's pixels as the layer stores them (PaintTile::set_pixel)
  sk_sp<SkRuntimeEffect> copy;          // the precision probe's pass-through
  // Protect Alpha, a blender: the written pixel keeps the page's alpha and its
  // color is rescaled to it (core protect_paint_alpha on premultiplied pixels).
  sk_sp<SkRuntimeEffect> protect_alpha;
  [[nodiscard]] bool valid() const noexcept;
};
[[nodiscard]] const Programs& programs();

// Pooled quantities per block, two per texel (mantissa and exponent each):
// weight, alpha, concentration, 38 absorptions and the straight color range.
inline constexpr int kAverageGroups = 24;

// The layer composite of core::paint_composite as shader uniforms.
[[nodiscard]] int blend_kind(core::BlendMode mode) noexcept;  // 0 normal, 1 add, 2 per channel
[[nodiscard]] int blend_code(core::BlendMode mode) noexcept;

}  // namespace vecto::renderer::paint_mix
