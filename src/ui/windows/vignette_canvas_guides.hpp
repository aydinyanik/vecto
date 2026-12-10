#pragma once
#include "../../renderer/vignette_overlay.hpp"
#include "vecto/core/editor_services.hpp"
namespace vecto::ui::windows {
std::optional<renderer::VignetteOverlay> vignette_canvas_guides(const core::EditorServices&);
}
