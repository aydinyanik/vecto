#pragma once
#include "vecto/core/evaluator.hpp"
#include <cstdint>
class SkCanvas;
namespace vecto::renderer {
struct CanvasOverlay;
struct RenderStageTimings;
class MotionLineCache;
void draw_canvas_overlay(SkCanvas& canvas, const CanvasOverlay& overlay,
                         const core::EvaluatedScene& scene,
                         std::uint32_t pixel_width, std::uint32_t pixel_height,
                         core::CanvasCamera camera = {}, double logical_width = 0.0,
                         double logical_height = 0.0, double device_scale = 1.0,
                         RenderStageTimings* timings = nullptr,
                         MotionLineCache* motion_line_cache = nullptr,
                         bool* refine_pending = nullptr);  // Set when the overlay needs another frame.
}
