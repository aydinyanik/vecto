#include "paint_indexed_edit.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace vecto::core {
namespace {
constexpr std::size_t kProjectedSelections = 8;

bool near(double a, double b) { return std::abs(a - b) <= 1e-9; }

// A whole-pixel offset between two grids, if `m` is one.
std::optional<std::pair<int, int>> pixel_offset(const AffineTransform& m) {
  if (!near(m.a, 1) || !near(m.b, 0) || !near(m.c, 0) || !near(m.d, 1)) return {};
  const auto dx = std::round(m.tx), dy = std::round(m.ty);
  if (!near(m.tx, dx) || !near(m.ty, dy)) return {};
  return std::pair{int(dx), int(dy)};
}
} // namespace

std::optional<AffineTransform> PaintLayerCommands::paint_pixels_to_world(const Uuid& id) const {
  const auto* layer = editor_.session_.document.raster.find_paint_layer(id);
  const auto world = editor_.session.displayed_document().world_matrix(id);
  if (!layer || !world) return {};
  return compose(*world, {1 / layer->density, 0, 0, 1 / layer->density, 0, 0});
}

const PixelMask* PaintLayerCommands::pixel_selection_for(const Uuid& layer) const {
  const auto& state = editor_.session_.pixel_selection;
  if (!state.active || state.mask.empty()) return nullptr;
  // A null mask means unrestricted editing; failed projection must block writes.
  static const PixelMask unavailable;
  const auto to_world = paint_pixels_to_world(layer);
  const auto from_world = to_world ? inverse(*to_world) : std::nullopt;
  if (!from_world) return layer == state.layer ? &state.mask : &unavailable;
  const auto to_layer = compose(*from_world, state.to_world);
  const auto offset = pixel_offset(to_layer);
  if (offset && offset->first == 0 && offset->second == 0) return &state.mask;
  for (auto it = projected_selections_.begin(); it != projected_selections_.end(); ++it)
    if (it->layer == layer && it->to_layer == to_layer && it->source == state.mask) {
      projected_selections_.splice(projected_selections_.begin(), projected_selections_, it);
      return &projected_selections_.front().mask;
    }
  PixelMask projected;
  try {
    projected = offset ? state.mask.translated(offset->first, offset->second) : transform_pixel_mask(state.mask, to_layer, false);
  } catch (const std::exception&) {
    return &unavailable;
  }
  std::erase_if(projected_selections_, [&](const ProjectedSelection& entry) { return !(entry.source == state.mask); });
  if (projected_selections_.size() >= kProjectedSelections) projected_selections_.pop_back();
  projected_selections_.push_front({layer, to_layer, state.mask, std::move(projected)});
  return &projected_selections_.front().mask;
}

PixelMask PaintLayerCommands::project_pixel_mask(const PixelMask& mask, const AffineTransform& mask_to_world,
                                                const Uuid& layer) const {
  const auto to_world = paint_pixels_to_world(layer);
  const auto from_world = to_world ? inverse(*to_world) : std::nullopt;
  if (!from_world) throw std::runtime_error("the Paint Layer is unavailable");
  const auto to_layer = compose(*from_world, mask_to_world);
  if (const auto offset = pixel_offset(to_layer)) return mask.translated(offset->first, offset->second);
  return transform_pixel_mask(mask, to_layer, false);
}

std::optional<Uuid> PaintLayerCommands::pixel_selection_target() const {
  if (!editor_.session_.document_open || editor_.session_.selection.ordered.size() != 1 || !editor_.session_.selection.primary) return {};
  const auto target = editor_.drawing_layers.exposed_paint_target(*editor_.session_.selection.primary);
  if (!target || !editor_.session_.document.raster.find_paint_layer(*target) || editor_.session_.document.effective_lock(*target, LockScope::full_branch) ||
      !editor_.session.evaluated_document().effective_visibility(*target)) return {};
  return target;
}

PixelRect PaintLayerCommands::pixel_selection_domain(const Uuid& id) const {
  const auto* layer = editor_.session_.document.raster.find_paint_layer(id);
  const auto world = editor_.session.evaluated_document().world_matrix(id);
  const auto inv = world ? inverse(*world) : std::nullopt;
  if (!layer || !inv) return {};
  // Transparent color regions are finite: the active artboard plus existing
  // native tiles, expressed in this layer's own pixel grid.
  const auto* board = editor_.session.evaluated_document().find_artboard(editor_.session.active_artboard_id());
  if (!board) return {};
  PixelRect content;
  const auto unite = [&](const PaintTileKey& key) {
    const PixelRect tile{key.x * kPaintTileSize, key.y * kPaintTileSize, kPaintTileSize, kPaintTileSize};
    if (content.empty()) {
      content = tile;
      return;
    }
    const int x0 = std::min(content.x, tile.x), y0 = std::min(content.y, tile.y);
    content = {x0, y0, std::max(content.x + content.width, tile.x + tile.width) - x0,
               std::max(content.y + content.height, tile.y + tile.height) - y0};
  };
  for (const auto& [key, tile] : layer->tiles) unite(key);
  if (layer->indexed)
    for (const auto& [key, tile] : layer->indexed->tiles) unite(key);
  // A dense layer (an image rasterized at a small size) can put the artboard far
  // above the working limit in its own pixels; then the layer's pixels bound the
  // domain, so selections keep working on everything the layer holds.
  const AffineTransform to_pixels = compose({layer->density, 0, 0, layer->density, 0, 0}, *inv);
  const auto board_world = editor_.session.evaluated_document().world_matrix(board->id).value_or(AffineTransform{});
  PixelRect domain = content;
  try {
    domain = unite_pixel_rects(transformed_pixel_rect(pixel_rect({0, 0, board->width, board->height}),
                                                      compose(to_pixels, board_world)), content);
  } catch (const std::runtime_error&) {
    if (content.empty()) throw;
  }
  return domain;
}

ActionResult PaintLayerCommands::set_pixel_selection(const Uuid& layer, PixelMask mask, std::string label, bool amend) {
  if (editor_.session_.transaction || editor_.session_.text_edit || pixel_selection_target() != layer) return {false, "Select one unlocked Paint Layer or exposed paint cel"};
  const auto to_world = paint_pixels_to_world(layer);
  if (!to_world) return {false, "Paint Layer is unavailable"};
  PixelSelectionState next{layer, std::move(mask), *to_world, true};
  next.active = !next.mask.empty();
  if (next == editor_.session_.pixel_selection) return {true, {}};
  auto& undo = editor_.session_.undo;
  if (amend && editor_.session_.redo.empty() && !undo.empty() && undo.back().selection_only && undo.back().label == label &&
      undo.back().after.pixel_selection == editor_.session_.pixel_selection) {
    editor_.session_.pixel_selection = std::move(next);
    static_cast<SnapshotState&>(undo.back().after) = editor_.snapshot_state();
    ++editor_.session_.history_revision; ++editor_.session_.selection_intent_generation;
    return {true, {}};
  }
  auto before = editor_.snapshot(true);
  editor_.session_.pixel_selection = std::move(next);
  editor_.append_history({std::move(label), {std::move(static_cast<SnapshotState&>(before)), {}},
                  {editor_.snapshot_state(), {}}, {}, {}, true});
  editor_.session_.redo.clear(); ++editor_.session_.history_revision; ++editor_.session_.selection_intent_generation;
  return {true, {}};
}

ActionResult PaintLayerCommands::deselect_pixels(bool reselect) {
  if (editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the current gesture first"};
  if (reselect && editor_.session_.pixel_selection.mask.empty()) return {false, "No previous pixel selection"};
  if (editor_.session_.pixel_selection.active == reselect) return {true, {}};
  auto before = editor_.snapshot(true);
  editor_.session_.pixel_selection.active = reselect;
  editor_.append_history({reselect ? "Reselect Pixels" : "Deselect Pixels", {std::move(static_cast<SnapshotState&>(before)), {}},
                  {editor_.snapshot_state(), {}}, {}, {}, true});
  editor_.session_.redo.clear(); ++editor_.session_.history_revision; ++editor_.session_.selection_intent_generation;
  return {true, {}};
}

ActionResult PaintLayerCommands::stream_pixel_selection(const Uuid& layer, PixelMask mask, std::optional<PaintTileMap> tiles) {
  if (!editor_.session_.transaction || pixel_selection_target() != layer) return {false, "Pixel selection target changed; cancel the transform"};
  if (tiles) {
    const auto result = stream_paint_layer_tiles(layer, std::move(*tiles));
    if (!result.ok) return result;
  }
  const auto to_world = paint_pixels_to_world(layer);
  if (!to_world) return {false, "Paint Layer is unavailable"};
  editor_.session_.pixel_selection = {layer, std::move(mask), *to_world, true};
  editor_.session_.pixel_selection.active = !editor_.session_.pixel_selection.mask.empty();
  ++editor_.session_.selection_intent_generation;
  return {true, {}};
}

ActionResult PaintLayerCommands::stream_floating_pixels(const Uuid& id, std::optional<PaintTileMap> tiles,
                                                        std::shared_ptr<const PaintFloatingPixels> floating) {
  if (!editor_.session_.transaction || pixel_selection_target() != id) return {false, "Pixel selection target changed; cancel the transform"};
  const auto* layer = editor_.session_.document.raster.find_paint_layer(id);
  if (!layer) return {false, "Paint Layer is unavailable"};
  if ((tiles || floating) && editor_.session_.document.paint_alpha_protected(id))
    return {false, "Protect Alpha is on: moving pixels would change this layer's transparency"};
  auto replacement = *layer;
  if (tiles) replacement.tiles = std::move(*tiles);
  replacement.floating = std::move(floating);
  if (!editor_.session_.document.raster.replace_paint_layer(id, std::move(replacement))) return {false, "Paint Layer edit was rejected"};
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  editor_.evaluate();
  return {true, {}};
}

ActionResult PaintLayerCommands::delete_selected_pixels() {
  const auto target = pixel_selection_target();
  const auto* mask = target ? pixel_selection_for(*target) : nullptr;
  if (!mask) return {false, "Select pixels on an unlocked Paint Layer first"};
  if (editor_.session_.document.paint_alpha_protected(*target))
    return {false, "Protect Alpha is on: deleting pixels would change this layer's transparency"};
  const auto selected = *mask;
  return edit_paint_layers({*target}, "Delete Selected Pixels", [&](PaintLayerIntent& layer) -> std::string {
    try {
      if (layer.indexed)
        return edit_indexed_pixels(layer, [&](const PaintLayerIntent& shown) { return erase_selected_pixels(shown, selected); });
      layer.tiles = erase_selected_pixels(layer, selected);
      return {};
    }
    catch (const std::exception& error) { return error.what(); }
  });
}
} // namespace vecto::core
