#pragma once
#include "vecto/core/paint_layer.hpp"

#include <array>

namespace vecto::core {

// Protect Alpha: an edit may change a pixel's color but never its transparency.
// These put each pixel's pre-edit alpha back after an edit wrote it. A pixel that
// was transparent stays transparent; a pixel the edit cleared keeps its old color.
// 8-bit tiles keep the edit's straight color; 16-bit float tiles rescale it.

// Pixels in the inclusive tile-local rectangle {x0, y0, x1, y1} of `after`;
// `before` is the pre-edit tile, null where it held nothing.
void protect_paint_alpha(const PaintTile* before, PaintTile& after, const std::array<int, 4>& rect) noexcept;

// Whole layers: tiles that were empty stay empty and removed tiles return.
[[nodiscard]] PaintTileMap protect_paint_alpha(const PaintTileMap& before, const PaintTileMap& after);

// Indexed Color: each pixel keeps its coverage and only a covered pixel may
// take another entry.
[[nodiscard]] PaintIndexTileMap protect_index_coverage(const PaintIndexTileMap& before, const PaintIndexTileMap& after);

}  // namespace vecto::core
