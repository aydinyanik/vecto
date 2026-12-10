#pragma once
#include "vecto/core/rig_weight_overlay.hpp"

#include <span>

class SkCanvas;

namespace vecto::core {
struct CanvasProjection;
}

namespace vecto::renderer {
// Weighted Rig Binding weights: each part's own coverage recolored by its weights,
// the unweighted pattern where it has none, and an outline around the part.
void draw_rig_weight_overlay(SkCanvas& canvas, const core::CanvasProjection& projection,
                             std::span<const core::RigWeightOverlayMesh> parts, double device_scale);
}  // namespace vecto::renderer
