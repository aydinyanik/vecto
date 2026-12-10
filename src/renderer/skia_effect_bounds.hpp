#pragma once
// The owner-local bounds an item's live-effect raster covers before mask clipping: its geometry,
// its strokes (base, appearance layers and style entries) and every style's effect bounds.
#include "include/core/SkRect.h"
class SkCanvas;
namespace vecto::core { struct DrawItem; struct Rect; }
namespace vecto::renderer::detail {
[[nodiscard]] core::Rect local_effect_bounds(const core::DrawItem&, bool include_effects = true) noexcept;
// An oversized effect raster keeps its resolution over a window around the `visible` part
// (snapped to quarter windows so small pans reuse the cache) instead of shrinking as a
// whole: conservative bounds of repeated or remapping FX can exceed any texture. The
// window's larger side is `side` owner units; the other side has the same slack around the
// visible part, so the window has the view's shape rather than a square's. Content beyond
// the window is not rendered. A visible part larger than the window is kept whole (its
// resolution then follows the device). Bounds wholly outside the window give an empty
// rect: nothing of the effect can reach the canvas.
[[nodiscard]] core::Rect visible_effect_window(core::Rect bounds, const SkRect& visible, double side) noexcept;
// The canvas's whole surface in local coordinates, the `visible` part for that window. A
// partial redraw's clip must not move the window, or neighbouring damage regions would
// show differently cropped results.
[[nodiscard]] SkRect canvas_local_bounds(const SkCanvas& canvas) noexcept;
// The raster rectangle of an effect larger than a surface: the region the visible part
// depends on (skia_effect_demand.hpp, complete even when content flows in from far
// outside the view), or the visible window of `window` owner units when a stage's
// sampling is not modeled. The visible part is snapped so small pans reuse the cache.
// `nested`: the canvas is another effect's raster (drawing_effect_source). It is covered as
// it is, plus the demand region or a fixed margin, without slack or snapping of its own.
[[nodiscard]] core::Rect oversized_effect_bounds(const core::DrawItem& item, core::Rect bounds,
                                                 const SkCanvas& canvas, double texel, double window,
                                                 bool nested);
// Marks the draw of an effect raster's source: what it draws lands on that raster, not on a
// view (the canvas, a playback fill frame, an artwork tile).
class EffectSourceScope final {
 public:
  EffectSourceScope() noexcept;
  ~EffectSourceScope();
  EffectSourceScope(const EffectSourceScope&) = delete;
  EffectSourceScope& operator=(const EffectSourceScope&) = delete;
};
[[nodiscard]] bool drawing_effect_source() noexcept;
}
