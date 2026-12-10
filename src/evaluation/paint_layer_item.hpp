#pragma once
#include "vecto/core/evaluator.hpp"

#include <optional>

namespace vecto::core {
// Local-space bounds of the layer's painted tiles; empty when nothing is painted.
[[nodiscard]] Rect paint_layer_local_bounds(const PaintLayerIntent&) noexcept;
// Raster draw item: the bounds rectangle drives selection/hit-testing while the
// renderer draws the shared immutable tiles. Empty layers produce no item.
[[nodiscard]] std::optional<DrawItem> make_paint_layer_item(
    const PaintLayerIntent&, const ArtboardIntent&, const Uuid& owner, AffineTransform world_matrix);
[[nodiscard]] bool same_paint_raster(const std::shared_ptr<const PaintRaster>&,
                                     const std::shared_ptr<const PaintRaster>&) noexcept;
}  // namespace vecto::core
