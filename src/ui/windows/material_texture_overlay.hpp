#pragma once
#include "renderer/skia_scene_draw.hpp"
namespace vecto::core {struct EditorServices;}
namespace vecto::ui::windows {
// Transient capture rectangles in workspace coordinates, using the current theme.
std::vector<renderer::CanvasOverlay::PerspectiveLine> material_texture_bounds(core::EditorServices&);
}
