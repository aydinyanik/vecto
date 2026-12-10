#pragma once

#include "vecto/core/document_value_types.hpp"

#include "include/core/SkRefCnt.h"

#include <functional>
#include <optional>

class SkCanvas;
class SkImage;
class SkImageFilter;

namespace vecto::core {
struct EvaluatedEffect;
}

namespace vecto::renderer {
struct SceneDrawMetrics;

namespace detail {
// The blurred, offset and tinted alpha of a Drop Shadow, Inner Shadow, Outer Glow or Inner
// Glow at `scale` pixels per unit. A null input reads the drawn image's own alpha.
[[nodiscard]] sk_sp<SkImageFilter> light_shadow_filter(const core::EvaluatedEffect& effect, double scale,
                                                       sk_sp<SkImageFilter> input);

// Where a light stage reads its caster when the effect raster alone gives another shadow
// than the object has. Two things make the raster insufficient, both only when zoomed in:
// - a raster windowed to the view ends inside the object, and the cut reads as the object's
//   end, so a shadow that reaches further than the window's margin thins out or vanishes;
// - Skia limits a blur to 532 pixels, so a wide blur gets narrower in document units.
// The frame covers the raster and the part of the object the shadow reads, at a density
// that follows the blur instead of the zoom: the shadow is the same picture at every zoom.
struct LightCasterFrame final {
  core::Rect bounds;
  double scale{};
  int width{};
  int height{};
  // The frame holds more of the object than the raster does.
  bool beyond_raster{};
};

// `caster_bounds` is the object's whole effect area before any window. Returns nullopt
// when the raster holds everything the stage reads at a blur size Skia renders in full.
[[nodiscard]] std::optional<LightCasterFrame> light_caster_frame(
    const core::EvaluatedEffect& effect, const core::Rect& raster_bounds, double raster_scale,
    const core::Rect& caster_bounds);

// Draws the object in the frame given by bounds and pixels per unit. Returns false when
// the object cannot be drawn outside its raster.
using LightCasterDraw = std::function<bool(SkCanvas&, const core::Rect&, double)>;

// The stage's shadow or glow rendered in `frame` and resampled to the raster's pixels:
// what light_shadow_filter gives on a raster holding the whole caster. Inside the raster
// the caster is `stage_input`; outside it is the object as `draw_caster` draws it, without
// what earlier FX did to its outline. Returns null when a surface could not be made.
[[nodiscard]] sk_sp<SkImageFilter> light_caster_blur(
    SkCanvas& target, const LightCasterFrame& frame, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& stage_input, const core::Rect& raster_bounds,
    const LightCasterDraw& draw_caster, SceneDrawMetrics& metrics);
}  // namespace detail
}  // namespace vecto::renderer
