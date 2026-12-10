#pragma once
#include "vecto/core/evaluator.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
enum class CameraNavigationMode { edit, orbit, fly };
// Camera pan is in logical viewport pixels; center and bounds are world units.
inline core::CanvasCamera canvas_camera_at(core::Rect artboard, double width,
    double height, core::Point center, double scale) {
  const auto fit = core::make_canvas_projection(artboard, width, height, 1.0, {});
  core::CanvasCamera camera;
  camera.zoom = std::clamp(scale / fit.scale, 0.05, 64.0);
  const auto projected = core::make_canvas_projection(artboard, width, height, 1.0, camera, false)
      .world_to_view(center);
  camera.pan = {width * 0.5 - projected.x, height * 0.5 - projected.y};
  return camera;
}

inline core::CanvasCamera canvas_camera_framing(core::Rect artboard,
    double width, double height, core::Rect bounds, double maximum_scale = 0) {
  double scale = std::min(std::max(1.0, width - 80.0) / std::max(1.0, bounds.width),
                                 std::max(1.0, height - 80.0) / std::max(1.0, bounds.height));
  if(maximum_scale>0) scale=std::min(scale,maximum_scale);
  return canvas_camera_at(artboard, width, height,
      {bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5}, scale);
}
} // namespace vecto::ui::windows
