#pragma once
#include "skia_scene_draw.hpp"

class SkCanvas;
namespace vecto::core { struct CanvasProjection; }

namespace vecto::renderer {
// A pixel selection in a display other than marching ants: Overlay tints the
// unselected pixels red, Greyscale and Spectrum replace the view with coverage.
// Masks and tiles upload once (per mask, per changed tile); drawing stays on
// the GPU with no readback.
void draw_pixel_selection_coverage(SkCanvas& canvas, const core::CanvasProjection& projection,
                                   const CanvasOverlay& overlay);
// Marching ants along the outline of overlay.pixel_selection_outline, found on
// the GPU from the mask's coverage (no contours, no per-frame CPU work).
void draw_pixel_selection_ants(SkCanvas& canvas, const core::CanvasProjection& projection,
                               const CanvasOverlay& overlay, double device_scale);
}  // namespace vecto::renderer
