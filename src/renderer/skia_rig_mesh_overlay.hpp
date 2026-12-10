#pragma once
// Mesh Rig Binding meshes (CanvasOverlay::rig_meshes).
#include "skia_scene_draw.hpp"

class SkCanvas;

namespace vecto::renderer {
// Hairline edges in a fixed mesh color with a dark shadow that reads on light and dark
// canvases. Physical-pixel canvas (no matrix).
void draw_rig_mesh_overlay(SkCanvas&, const core::CanvasProjection&, const CanvasOverlay&, double device_scale);
}  // namespace vecto::renderer
