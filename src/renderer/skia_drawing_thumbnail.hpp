#pragma once
#include "vecto/core/evaluator.hpp"

#include <array>
#include <vector>

namespace vecto::renderer {
// CPU-rasterized preview of evaluated items on one artboard's paper, showing
// the world rectangle `frame`, for background thumbnail workers. Returns linear
// working-space premultiplied pixels (width x height), or empty on failure.
// Paint Layers are drawn from block-averaged levels; the calling thread's
// renderer caches are released.
[[nodiscard]] std::vector<std::array<float, 4>> render_artboard_thumbnail(
    const core::EvaluatedArtboard& board, core::Rect frame, std::vector<core::DrawItem> items, int width, int height);
}  // namespace vecto::renderer
