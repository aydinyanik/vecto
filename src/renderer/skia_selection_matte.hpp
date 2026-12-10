#pragma once
#include "vecto/core/pixel_selection_refine_edge.hpp"

namespace vecto::renderer {
// Pixel Select's Refine Edge solve on a process-wide private GPU context (one
// solve at a time, off the UI thread): the colors and trimap are uploaded, the
// shared matting solver runs at Final quality, and the alpha (and, on request,
// the decontaminated foreground) is read back once, since the selection is CPU
// data. Regions above 32 million pixels or 16384 pixels on a side are refused.
[[nodiscard]] core::RefineEdgeMatteSolver refine_edge_matte_solver();
}  // namespace vecto::renderer
