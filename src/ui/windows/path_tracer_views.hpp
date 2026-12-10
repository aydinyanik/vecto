#pragma once
// The canvas path tracer's view of each published artboard (PathTracerController::frame), outside the
// canvas widget so its camera choice is checked on its own (vecto.tracking.canvas_ui).
#include "product_canvas_path_tracer.hpp"
#include <vector>

namespace vecto::ui::windows {
// One entry per artboard of `scene`: the navigation view when one is active on that artboard, else the
// output camera as the frame evaluated it (a 3-D Layer's scope carries it, Solved Camera writes included,
// TRACK-004 WRAP-B: the Final output traces through the same camera), else the `sampled` document's
// output camera (that document restores graph inputs for the inspector); an error when none applies.
[[nodiscard]] std::vector<PathTracerController::ArtboardView> path_tracer_views(const core::EvaluatedScene& scene,
    const core::Document& sampled, const core::EditorCameraView* navigation, const core::CanvasProjection& projection,
    unsigned physical_width, unsigned physical_height);
}
