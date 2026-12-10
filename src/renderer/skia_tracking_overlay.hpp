#pragma once
#include "tracking_overlay.hpp"
class SkCanvas;
namespace vecto::core { struct CanvasProjection; }
namespace vecto::renderer {
struct CanvasBackgroundPalette;
void draw_tracking_overlay(SkCanvas&, const TrackingOverlay&,
    const core::CanvasProjection&, const CanvasBackgroundPalette&, double device_scale);
// The surfaces and the Surface Track picks of an overlay (skia_tracking_surface_overlay.cpp).
void draw_tracking_surfaces(SkCanvas&, const TrackingOverlay&, const core::CanvasProjection&, const CanvasBackgroundPalette&,
    double device_scale);
}
