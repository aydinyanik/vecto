#pragma once
#include "../../modifiers/slice_extend_path.hpp"
#include "../../renderer/skia_scene_draw.hpp"

namespace vecto::ui::windows {
void append_slice_extend_guides(const core::EvaluatedScene& scene,const core::BendIntent& intent,
    core::AffineTransform world,double scale,renderer::CanvasOverlay& overlay);
} // namespace vecto::ui::windows
