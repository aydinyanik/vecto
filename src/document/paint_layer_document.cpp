#include "vecto/core/document.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::core {
// Only Paint Layers and Drawing Layers take the bit, so any marked ancestor is
// the layer itself or the Drawing Layer (or drawing group) holding the cel.
bool Document::paint_alpha_protected(const Uuid& paint_layer) const noexcept {
  for (std::optional<Uuid> cursor = paint_layer; cursor; cursor = parent_of(*cursor)) {
    const auto locks = locks_of(*cursor);
    if (locks && locks->protects_alpha()) return true;
  }
  return false;
}

const PaintLayerIntent* RasterFamily::find_paint_layer(const Uuid& id) const noexcept {
  return doc().indexed(doc().paint_layers_, id);
}
Uuid RasterFamily::create_paint_layer(const HierarchyTarget& target, PaintLayerIntent layer) {
  const auto* board = doc().find_artboard(target.artboard);
  if (!board || !valid_paint_layer(layer) || board->locks.contains(LockScope::hierarchy) ||
      (target.parent && doc().effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  layer.id = make_uuid_v7(); layer.parent.reset(); layer.children.clear();
  // Inside a Pattern a new layer paints at the Pattern's Quality (pixels per unit).
  if (layer.tiles.empty())
    for (auto cursor = target.parent; cursor; cursor = doc().parent_of(*cursor))
      if (const auto* group = doc().find_group(*cursor); group && group->pattern) {
        layer.density = group->pattern->quality;
        break;
      }
  const auto id = layer.id;
  doc().append(doc().paint_layers_, std::move(layer));
  if (!doc().attach(id, target)) { doc().pop_back(doc().paint_layers_); return {}; }
  doc().append(doc().appearances_, {id, {}, {}});
  if (!doc().finite()) { doc().detach(id); doc().pop_back(doc().appearances_); doc().pop_back(doc().paint_layers_); return {}; }
  doc().mark_changed({id}, true);
  return id;
}
bool RasterFamily::replace_paint_layer(const Uuid& id, PaintLayerIntent layer) {
  auto* value = doc().mutable_find<PaintLayerIntent>(id);
  if (!value || layer.id != id || layer.parent != value->parent ||
      layer.children != value->children || !valid_paint_layer(layer)) return false;
  // Density is fixed once pixels exist; changing it needs resampled pixels
  // (resample_paint_layer). Tile formats must match the layer (valid_paint_layer).
  if (!value->tiles.empty() && !layer.tiles.empty() && layer.density != value->density &&
      same_paint_tiles(layer.tiles, value->tiles)) return false;
  auto previous = std::move(*value);
  *value = std::move(layer);
  if (!doc().finite()) { *value = std::move(previous); return false; }
  doc().mark_changed({id}, false);
  return true;
}
bool RasterFamily::resample_paint_layer(const Uuid& id, double density) {
  auto* value = doc().mutable_find<PaintLayerIntent>(id);
  if (!value || !std::isfinite(density) || density < kMinimumPaintDensity || density > kMaximumPaintDensity ||
      (value->floating && !value->floating->tiles.empty())) return false;
  if (value->density == density) return true;
  // Indexed pixels live outside tiles; resampling that empty map would resize artwork.
  // Preserve their slots and color animation until an indexed resampler is available.
  if (value->indexed && !value->indexed->tiles.empty()) return false;
  PaintTileMap tiles;
  try {
    tiles = resample_paint_tiles(value->tiles, value->format, value->density, density);
  } catch (const std::length_error&) {
    return false;
  }
  if (tiles.size() > kMaximumPaintTiles) return false;
  value->tiles = std::move(tiles);
  value->density = density;
  doc().mark_changed({id}, false);
  return true;
}
} // namespace vecto::core
