#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/core/paint_layer_stroke.hpp"

#include <cstddef>
#include <functional>
#include <memory>

namespace vecto::renderer {
// Sample All Layers: renders the first `count` items of `scene` (everything
// drawn below a Paint Layer) on the layer's pixel grid, one tile per call, on
// CPU raster surfaces. `world_to_pixel` maps world points to layer pixels. The
// scene is shared, not copied, until the first tile; each call releases the
// calling thread's renderer caches.
[[nodiscard]] core::PaintBackdrop::Renderer paint_backdrop_renderer(
    std::shared_ptr<const core::EvaluatedScene> scene, std::size_t count, core::AffineTransform world_to_pixel);
// Fill sampling: the same rendering of the first `count` items, with only the
// items `keep` accepts painted; the others stay in place as invisible items so
// composite scopes keep their item ranges.
[[nodiscard]] core::PaintBackdrop::Renderer paint_sample_renderer(
    std::shared_ptr<const core::EvaluatedScene> scene, std::size_t count, core::AffineTransform world_to_pixel,
    std::function<bool(const core::DrawItem&)> keep);
}  // namespace vecto::renderer
