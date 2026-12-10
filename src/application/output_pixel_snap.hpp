#pragma once

#include "vecto/application/output.hpp"

namespace vecto::application {

// Pixel-art output (OUTPUT-005): attaches the render setting's Pixel Snap offsets,
// Anti-aliasing and Upscale to an evaluated output frame. `frame` is the document
// as sampled for that frame. Vector formats and default settings attach nothing.
void attach_output_pixel_grid(core::EvaluatedScene& scene, const core::Document& frame,
                              const OutputSnapshot& snapshot);

}  // namespace vecto::application
