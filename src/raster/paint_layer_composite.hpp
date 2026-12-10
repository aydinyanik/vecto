#pragma once
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/paint_layer.hpp"

namespace vecto::core::paint_composite {

// Sample All Layers sees the layer as it is drawn: at its opacity and in its
// blend mode over the backdrop. An effect sets a target for that visible pixel
// and the layer is solved back from it, so a pass that changes nothing leaves
// the picture alone and layers below full opacity never fade. Per-channel modes
// mirror the renderer (Skia's modes and the managed blend shader, with coverage
// in linear premultiplied color and the formula in the document blend-mode
// space); the non-separable modes and Erase read and solve as
// Normal. Normal and Add solve directly; the other modes search each channel.
struct Layer final {
  float opacity{1};
  BlendMode mode{BlendMode::normal};
  BlendModeSpace space{BlendModeSpace::perceptual};
};

[[nodiscard]] PaintPixel visible(const Layer& layer, const PaintPixel& pixel, const PaintPixel& under) noexcept;

// The layer pixel nearest `pixel` whose visible result is `target` (or as
// close as the layer can get, when its opacity cannot reach it).
[[nodiscard]] PaintPixel solve(const Layer& layer, const PaintPixel& target, const PaintPixel& pixel,
                               const PaintPixel& under) noexcept;

}  // namespace vecto::core::paint_composite
