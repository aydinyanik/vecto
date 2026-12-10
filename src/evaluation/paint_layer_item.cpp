#include "paint_layer_item.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/paint_indexed.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core {

namespace {
// Tile extent in layer pixels.
template <class Tiles>
Rect tile_bounds(const Tiles& tiles) noexcept {
  double x0 = std::numeric_limits<double>::max(), y0 = x0, x1 = -x0, y1 = -x0;
  for (const auto& [key, tile] : tiles) {
    x0 = std::min(x0, double(key.x)); y0 = std::min(y0, double(key.y));
    x1 = std::max(x1, double(key.x) + 1); y1 = std::max(y1, double(key.y) + 1);
  }
  return {x0 * kPaintTileSize, y0 * kPaintTileSize, (x1 - x0) * kPaintTileSize, (y1 - y0) * kPaintTileSize};
}
}  // namespace

Rect paint_layer_local_bounds(const PaintLayerIntent& layer) noexcept {
  // Indexed Color keeps its pixels in index tiles.
  if (layer.indexed) {
    if (layer.indexed->tiles.empty()) return {};
    const auto bounds = tile_bounds(layer.indexed->tiles);
    const double scale = 1 / layer.density;
    return {bounds.x * scale, bounds.y * scale, bounds.width * scale, bounds.height * scale};
  }
  const bool floating = layer.floating && !layer.floating->tiles.empty();
  if (layer.tiles.empty() && !floating) return {};
  auto bounds = layer.tiles.empty() ? Rect{} : tile_bounds(layer.tiles);
  if (floating) {
    const auto moved = transformed_bounds(tile_bounds(layer.floating->tiles), layer.floating->matrix);
    if (layer.tiles.empty()) bounds = moved;
    else {
      const double x1 = std::max(bounds.x + bounds.width, moved.x + moved.width);
      const double y1 = std::max(bounds.y + bounds.height, moved.y + moved.height);
      bounds.x = std::min(bounds.x, moved.x); bounds.y = std::min(bounds.y, moved.y);
      bounds.width = x1 - bounds.x; bounds.height = y1 - bounds.y;
    }
  }
  const double scale = 1 / layer.density;
  return {bounds.x * scale, bounds.y * scale, bounds.width * scale, bounds.height * scale};
}

std::optional<DrawItem> make_paint_layer_item(const PaintLayerIntent& layer, const ArtboardIntent& artboard,
                                              const Uuid& owner, AffineTransform world_matrix) {
  if (!layer.enabled) return std::nullopt;
  const auto bounds = paint_layer_local_bounds(layer);
  if (bounds.empty()) return std::nullopt;
  auto path = transform_canonical_path(
      std::make_shared<const CanonicalPath>(make_rounded_rectangle_path(bounds.width, bounds.height, 0)),
      {1, 0, 0, 1, bounds.x + bounds.width / 2, bounds.y + bounds.height / 2});
  if (!path) return std::nullopt;
  DrawItem item{owner, std::move(path), {}, decompose(world_matrix).value_or(TransformIntent{}),
                Color{0, 0, 0, 0}, artboard.id};
  if (owner != layer.id) item.source = layer.id;
  item.world_matrix = world_matrix;
  item.local_bounds = item.path->bounds;
  item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
  item.visual_bounds = padded(item.transformed_bounds, 1.0);
  const auto& t = item.transformed_bounds;
  if (!std::isfinite(t.x) || !std::isfinite(t.y) || !std::isfinite(t.width) || !std::isfinite(t.height) ||
      t.empty()) return std::nullopt;
  // Indexed pixels resolve with the entry colors of this (sampled) document, so
  // swatch edits and color keys recolor them without touching the stored slots.
  item.paint_raster = std::make_shared<const PaintRaster>(PaintRaster{layer.density, layer.format,
      layer.indexed ? resolve_indexed_paint(*layer.indexed, layer.format) : layer.tiles, layer.resampling, layer.floating});
  return item;
}

bool same_paint_raster(const std::shared_ptr<const PaintRaster>& a,
                       const std::shared_ptr<const PaintRaster>& b) noexcept {
  return a == b || (a && b && a->density == b->density && a->format == b->format &&
                    same_paint_tiles(a->tiles, b->tiles) && a->floating == b->floating);
}

}  // namespace vecto::core
