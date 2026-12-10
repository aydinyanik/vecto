#pragma once

#include "renderer/skia_scene_draw.hpp"
#include "image_trace_output.hpp"

#include <cmath>
#include <span>

namespace vecto::ui::windows {

// Read the evaluated contours without creating authored anchors/UUIDs. Keep the
// same closing-anchor merge and quadratic handles as Convert to Curves.
void append_image_trace_path_nodes(const core::CanonicalPath& path,
    core::AffineTransform world, renderer::CanvasOverlay& overlay);

void append_image_trace_preview(const core::Document& document,
    const core::EvaluatedScene& scene, std::span<const core::Uuid> selection,
    renderer::CanvasOverlay& overlay);

} // namespace vecto::ui::windows
