#pragma once
#include "skia_scene_draw.hpp"

class SkCanvas;

namespace vecto::renderer {
// The Clone Stamp source marker and its preview clipped to the brush. Paint tiles
// and images draw from their resident GPU copies, so hovering reads nothing back.
void draw_clone_stamp_overlay(SkCanvas& canvas, const core::CanvasProjection& projection,
                              const CanvasOverlay& overlay, double device_scale);
}  // namespace vecto::renderer
