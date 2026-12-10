#pragma once
// Shared pixel-grid helpers of Rasterize, Rasterize Image and Apply Scale
// (rasterize_editor.cpp, apply_scale_editor.cpp).
#include "vecto/core/paint_layer_commands.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace vecto::core::rasterize_detail {

[[nodiscard]] inline std::int64_t tile_of(std::int64_t pixel) noexcept {
  return pixel >= 0 ? pixel / kPaintTileSize : -((-pixel + kPaintTileSize - 1) / kPaintTileSize);
}

struct PixelGrid final {
  double density{};
  std::int64_t x0{}, y0{}, x1{}, y1{};  // Layer pixels, half-open.
};

// The pixel grid covering `visual` for a layer whose pixel (0, 0) is at `anchor`.
// Halves the density until the grid fits the Paint Layer limits.
[[nodiscard]] std::optional<PixelGrid> fit_grid(Rect visual, Point anchor, double density);

// Renders `scene` over the grid into the tiles of a layer whose pixel (0, 0) is at `anchor`.
// With `repeat` 2 each rendered pixel fills a 2x2 block of a layer at twice the grid
// density, whose pixel (0, 0) is `offset` of its pixels before the anchor.
ActionResult render_tiles(const BranchRasterizer& rasterizer, const EvaluatedScene& scene, const PixelGrid& grid,
                          Point anchor, PaintPixelFormat format, PaintTileMap& tiles, int repeat = 1,
                          std::array<std::int64_t, 2> offset = {});

// `item` (an object's own pixels, from PaintLayerCommands::capture_own_pixels) drawn alone
// on a board covering `page`, mapped from its local space by `local`. `bounds` is the
// item's local bounds after `local`.
[[nodiscard]] EvaluatedScene local_item_scene(const EvaluatedScene& frame, const EvaluatedArtboard& artboard,
                                              DrawItem item, Rect page, Rect bounds, AffineTransform local);

// Pixels per local unit of the Paint Layer holding `item`'s image at its own resolution.
[[nodiscard]] double image_layer_density(const DrawItem& item);

// Renders the part of `item`'s image inside `area` (local units) into `layer`, on the
// same pixel grid the whole image would use, and sets the layer's density and format.
// Fails naming `layer` when the grid cannot fit. Empty tiles mean nothing was visible.
ActionResult render_image_layer(const BranchRasterizer& rasterizer, const EvaluatedScene& frame,
                                const EvaluatedArtboard& artboard, DrawItem item, Rect area, PaintLayerIntent& layer);

}  // namespace vecto::core::rasterize_detail
