#pragma once

#include "vecto/application/composition_proof.hpp"
#include "vecto/core/evaluator.hpp"
#include "skia_scene_draw.hpp"

class SkCanvas;

namespace vecto::renderer {

// Presenter display pass shared by both platforms: restores the display-referred
// workspace background and grid outside the artboards, then draws active-board
// outlines. A zero logical size derives from the presented pixel size.
void draw_display_chrome(SkCanvas& canvas, const core::EvaluatedScene& scene,
                         const core::CanvasCamera& camera, const CanvasOverlay* overlay,
                         double logical_width, double logical_height, double device_scale,
                         application::PhysicalSize pixels);

}  // namespace vecto::renderer
