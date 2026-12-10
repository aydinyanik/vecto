#pragma once

#include "vecto/core/canvas_view_rotation.hpp"
#include "vecto/core/evaluator.hpp"

#include <cstdint>

namespace vecto::renderer {

// The unrotated working image a presenter draws for one canvas view, and the
// transform that turns it onto the screen (docs/workflows/application-ui.md,
// "Canvas transforms and widgets"). Without rotation the working image is the
// viewport itself and nothing changes; with rotation it grows by whole device
// pixels on each side, centered on the viewport center, so artwork tiles and
// pixel snapping stay exact and only the final display draw resamples.
struct WorkingCanvasView final {
  std::uint32_t pixel_width{};
  std::uint32_t pixel_height{};
  core::CanvasCamera camera{};
  double logical_width{};
  double logical_height{};
  bool oriented{};
  // Physical working pixels -> physical screen pixels (identity while upright).
  core::AffineTransform working_to_screen{};
};

[[nodiscard]] WorkingCanvasView working_canvas_view(core::CanvasViewRotation rotation,
                                                    core::CanvasCamera camera,
                                                    double logical_width,
                                                    double logical_height,
                                                    double device_scale,
                                                    std::uint32_t pixel_width,
                                                    std::uint32_t pixel_height) noexcept;

}  // namespace vecto::renderer
