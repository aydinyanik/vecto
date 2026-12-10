#pragma once
// The Combine Channels graph node (docs/features/procedural-materials.md, section 4.1): one
// GPU draw packs one channel of each of its four inputs into one image.

#include "skia_graph_side_image.hpp"

#include "include/core/SkRefCnt.h"

class SkImage;
class SkSurface;

namespace vecto::core {
struct EvaluatedEffect;
}  // namespace vecto::core

namespace vecto::renderer::detail {

// Draws into `target` the Color image whose encoded red, green, blue and alpha are the
// channels `effect` picks from `red` (its primary input) and from the Green, Blue and Alpha
// images in `sides` (core::fx_graph_side_inputs order). A Data input (bit set in
// effect.fx_graph_data_inputs) gives its number, a Color input its encoded channel or
// luminance (alpha as is). Unconnected inputs give 0, and alpha 1 while Alpha is unconnected.
// False when the shader could not be made.
bool draw_combine_channels(SkSurface& target, const core::EvaluatedEffect& effect, const sk_sp<SkImage>& red,
                           GraphSideImages sides);

}  // namespace vecto::renderer::detail
