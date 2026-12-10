#pragma once
// Shared pieces of the smart Pixel Select modes (smart_pixel_selection*.cpp).
#include "vecto/application/smart_pixel_selection.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace vecto::application::detail {

// Calls `visit(x, y, rgba)` with straight sRGB bytes for every stored pixel of
// `layer` inside `rect`, tile by tile. Pixels without a tile are not visited.
template <class Visit>
void for_each_layer_pixel(const core::PaintLayerIntent& layer, core::PixelRect rect, std::stop_token stop, Visit&& visit) {
  const auto tile_of = [](int p) { return p >= 0 ? p / core::kPaintTileSize : (p + 1) / core::kPaintTileSize - 1; };
  const int tx0 = tile_of(rect.x), tx1 = tile_of(rect.x + rect.width - 1);
  const int ty0 = tile_of(rect.y), ty1 = tile_of(rect.y + rect.height - 1);
  for (int ty = ty0; ty <= ty1; ++ty) {
    for (int tx = tx0; tx <= tx1; ++tx) {
      core::check_pixel_selection_work(rect, stop);
      const auto found = layer.tiles.find({tx, ty});
      if (found == layer.tiles.end() || !found->second) continue;
      const auto& tile = *found->second;
      const int ox = tx * core::kPaintTileSize, oy = ty * core::kPaintTileSize;
      const int x0 = std::max(rect.x, ox), x1 = std::min(rect.x + rect.width, ox + core::kPaintTileSize);
      const int y0 = std::max(rect.y, oy), y1 = std::min(rect.y + rect.height, oy + core::kPaintTileSize);
      for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
          const auto index = std::size_t(y - oy) * core::kPaintTileSize + std::size_t(x - ox);
          visit(x, y, core::paint_tile_rgba8(tile, index));
        }
      }
    }
  }
}

// for_each_layer_pixel over bands of `rows` rows of `rect`, split across the work
// pool. `visit` may only write state that belongs to its band's rows.
template <class Visit>
void for_each_layer_pixel_parallel(const core::PaintLayerIntent& layer, core::PixelRect rect, int rows,
                                   std::stop_token stop, Visit&& visit) {
  if (rect.empty()) return;
  rows = std::max(1, rows);
  const auto bands = std::size_t((rect.height + rows - 1) / rows);
  core::parallel_work(bands, std::size_t(rect.width) * std::size_t(rect.height), [&](std::size_t band) {
    const int top = rect.y + int(band) * rows;
    const core::PixelRect part{rect.x, top, rect.width, std::min(rows, rect.y + rect.height - top)};
    for_each_layer_pixel(layer, part, stop, visit);
  });
}

// `rect` box-filtered to at most `extent` pixels on the long side.
[[nodiscard]] std::shared_ptr<const SmartSelectionImage> layer_image(const core::PaintLayerIntent&, core::PixelRect rect,
                                                                     int extent, std::stop_token);

// A selection from signed coverage on a grid stretched over `rect`: bilinear,
// with a crisp antialiased outline at the zero crossing. Only the bounding box
// of the inside is visited.
[[nodiscard]] core::PixelMask signed_grid_mask(std::span<const float> grid, int width, int height, core::PixelRect rect,
                                               std::stop_token);

}  // namespace vecto::application::detail
