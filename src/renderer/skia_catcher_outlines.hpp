#pragma once
// Shadow catcher and area light outlines of the 2.5D view (CanvasOverlay::catcher_outlines,
// CanvasOverlay::light_outlines) and camera gizmos (CanvasOverlay::camera_gizmos).
#include "skia_scene_draw.hpp"

class SkCanvas;

namespace vecto::renderer {
// Thin dashed quads in the palette's catcher colours; selected catchers are solid and
// stronger. Physical-pixel canvas (no matrix), like the other overlay guides.
void draw_catcher_outlines(SkCanvas&, const core::CanvasProjection&, const CanvasOverlay&, double device_scale);
// Camera gizmos (CanvasOverlay::camera_gizmos): the body slightly stronger than its field-of-view
// lines and its dashed focus plane, in the palette's camera colours; a selected camera uses the
// selected colour.
void draw_camera_gizmos(SkCanvas&, const core::CanvasProjection&, const CanvasOverlay&, double device_scale);
// The selected points of a Gaussian Splat (CanvasOverlay::selected_splat_points): dots in the
// selected-outline colour of the canvas theme.
void draw_selected_splat_points(SkCanvas&, const core::CanvasProjection&, const CanvasOverlay&, double device_scale);
}  // namespace vecto::renderer
