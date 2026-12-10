#include "canvas_view_presentation.hpp"

namespace vecto::renderer {

WorkingCanvasView working_canvas_view(core::CanvasViewRotation rotation,
                                      core::CanvasCamera camera, double logical_width,
                                      double logical_height, double device_scale,
                                      std::uint32_t pixel_width,
                                      std::uint32_t pixel_height) noexcept {
  WorkingCanvasView view{pixel_width, pixel_height, camera, logical_width, logical_height};
  if (rotation.identity()) return view;
  const auto margin = core::rotated_viewport_margin(rotation, pixel_width, pixel_height);
  const double scale = device_scale > 0.0 ? device_scale : 1.0;
  view.oriented = true;
  view.pixel_width = pixel_width + 2U * margin.x;
  view.pixel_height = pixel_height + 2U * margin.y;
  // Keep the window's fitted zoom while projecting onto the larger working
  // image; the projection then shifts by exactly the whole-pixel margin.
  view.camera.fit_width = logical_width;
  view.camera.fit_height = logical_height;
  view.logical_width = logical_width + 2.0 * margin.x / scale;
  view.logical_height = logical_height + 2.0 * margin.y / scale;
  // screen = screen_center + R * F * (working - working_center), the same turn
  // as the canvas's ViewOrientation, in physical pixels.
  const auto orientation = core::make_view_orientation(rotation, {});
  const auto x_axis = orientation.vector_to_screen({1.0, 0.0});
  const auto y_axis = orientation.vector_to_screen({0.0, 1.0});
  const auto origin = orientation.vector_to_screen({-(view.pixel_width * 0.5), -(view.pixel_height * 0.5)});
  view.working_to_screen = {x_axis.x, x_axis.y, y_axis.x, y_axis.y,
                            pixel_width * 0.5 + origin.x, pixel_height * 0.5 + origin.y};
  return view;
}

}  // namespace vecto::renderer
