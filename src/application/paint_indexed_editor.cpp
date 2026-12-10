#include "paint_indexed_edit.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/paint_indexed.hpp"
#include "vecto/core/paint_alpha_protect.hpp"
#include "vecto/core/swatch.hpp"

#include <algorithm>
#include <cmath>

// Indexed Color commands (docs/features/fill.md, FILL-004): Convert to Indexed
// Color, Flatten, selecting an entry's pixels and the fills writing entries.
// Linking, Make Unique and Relink are the shared swatch commands on each entry's
// color property (paint.index.<entry>.color).
namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

std::array<std::uint8_t, 3> straight_rgb(const Color& color) {
  const auto c = color_in_space(color, ColorSpace::linear_srgb);
  const auto bytes = PaintTile::encode_rgba8({float(c.red), float(c.green), float(c.blue), 1}, .5F);
  return {bytes[0], bytes[1], bytes[2]};
}
}  // namespace

namespace {
// The slot (1-based) of the entry for `color`: linked to `swatch` when given
// (linking a new entry), else an unlinked entry displaying the same color in
// `shown` (sampled animation), else a new private entry. The layer in
// `document` is updated when an entry is added.
std::string indexed_slot(Document& document, const Document& shown, const Uuid& layer, const PaintPixel& color,
                         Uuid swatch, std::uint16_t& slot) {
  // Only Global swatches link; a deleted or Plain one leaves the fill private.
  if (const auto* found = swatch.empty() ? nullptr : document.swatches.find_swatch(swatch);
      !found || found->type == SwatchType::plain || found->kind != SwatchKind::color)
    swatch = {};
  const auto* source = document.raster.find_paint_layer(layer);
  if (!source || !source->indexed) return "Paint Layer is unavailable";
  const float alpha = std::max(color[3], 1e-6F);
  const Color ink = color_in_space(Color(color[0] / alpha, color[1] / alpha, color[2] / alpha, 1.0, ColorSpace::linear_srgb),
                                   ColorSpace::srgb);
  const auto rgb = straight_rgb(ink);
  const auto& entries = source->indexed->entries;
  const auto* displayed = shown.raster.find_paint_layer(layer);
  const auto displayed_color = [&](const PaintColorEntry& entry) {
    if (displayed && displayed->indexed)
      if (const auto found = std::ranges::find(displayed->indexed->entries, entry.id, &PaintColorEntry::id);
          found != displayed->indexed->entries.end()) return found->color;
    return entry.color;
  };
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const auto* link = swatch_link(document, {layer, paint_index_color_property(entries[i].id)});
    if (swatch.empty() ? !link && straight_rgb(displayed_color(entries[i])) == rgb : link && link->swatch == swatch) {
      slot = std::uint16_t(i + 1);
      return {};
    }
  }
  if (entries.size() >= kMaximumPaintColorEntries) return "This layer has too many colors";
  auto value = *source;
  value.indexed->entries.push_back({make_uuid_v7(), ink});
  const auto created = value.indexed->entries.back().id;
  slot = std::uint16_t(value.indexed->entries.size());
  if (!document.raster.replace_paint_layer(layer, std::move(value))) return "Paint Layer edit was rejected";
  if (!swatch.empty() && document.swatches.link_swatch(swatch, {{layer, paint_index_color_property(created)}}) != 1)
    return "The fill could not be linked to its swatch";
  return {};
}
}  // namespace

std::string write_indexed_fill(Document& document, const Document& shown, const Uuid& layer, const PaintFillRegion& region,
                               const PaintPixel& color, bool behind_lines, PaintFillTarget target, const Uuid& swatch,
                               const PixelMask* selection) {
  if (color[3] <= 0) return {};
  std::uint16_t slot{};
  if (auto error = indexed_slot(document, shown, layer, color, swatch, slot); !error.empty()) return error;
  auto value = *document.raster.find_paint_layer(layer);
  try {
    auto filled = fill_index_pixels(*value.indexed, region, slot, std::clamp(color[3], 0.F, 1.F), selection, target,
                                    behind_lines);
    value.indexed->tiles = document.paint_alpha_protected(layer) ? protect_index_coverage(value.indexed->tiles, filled)
                                                                 : std::move(filled);
  } catch (const std::exception& error) {
    return error.what();
  }
  if (!document.raster.replace_paint_layer(layer, std::move(value))) return "Paint Layer edit was rejected";
  return {};
}

std::string ensure_indexed_entry(Document& document, const Document& shown, const Uuid& layer, const PaintPixel& color,
                                 const Uuid& swatch) {
  std::uint16_t slot{};
  return color[3] <= 0 ? std::string{} : indexed_slot(document, shown, layer, color, swatch, slot);
}

std::string edit_indexed_pixels(PaintLayerIntent& layer, const std::function<PaintTileMap(const PaintLayerIntent&)>& edit) {
  if (!layer.indexed) return "The layer does not use Indexed Color";
  auto shown = layer;
  shown.indexed.reset();
  shown.tiles = resolve_indexed_paint(*layer.indexed, layer.format);
  const auto edited = edit(shown);
  layer.indexed->tiles = apply_indexed_edit(*layer.indexed, shown.tiles, edited);
  return {};
}

std::string map_indexed_stream(const Document& before, const Document& evaluated, const Uuid& layer,
                               PaintLayerIntent& replacement, const PaintTileMap& tiles) {
  const auto* start = before.raster.find_paint_layer(layer);
  const auto* shown = evaluated.raster.find_paint_layer(layer);
  if (!start || !start->indexed || !replacement.indexed) return "Indexed Color changed during the stroke";
  // Entry colors as displayed (keyed or swatch-linked) so pixels map back exactly.
  PaintIndexedColor base{replacement.indexed->entries, start->indexed->tiles};
  if (shown && shown->indexed && shown->indexed->entries.size() == base.entries.size()) base.entries = shown->indexed->entries;
  try {
    replacement.indexed->tiles = apply_indexed_edit(base, resolve_indexed_paint(base, replacement.format), tiles);
  } catch (const std::exception& error) {
    return error.what();
  }
  return {};
}

std::optional<PaintTileMap> PaintLayerCommands::paint_layer_pixels(const Uuid& id) const {
  // Displayed pixels: indexed layers resolve with their sampled entry colors.
  const auto* layer = editor_.session.evaluated_document().raster.find_paint_layer(id);
  if (!layer) return std::nullopt;
  return layer->indexed ? resolve_indexed_paint(*layer->indexed, layer->format) : layer->tiles;
}

std::optional<IndexedConversionSummary> PaintLayerCommands::indexed_conversion_summary(const Uuid& id) const {
  const auto* layer = editor_.session_.document.raster.find_paint_layer(id);
  if (!layer || layer->indexed) return std::nullopt;
  const auto conversion = index_paint_tiles(layer->tiles);
  if (!conversion) return IndexedConversionSummary{kMaximumPaintColorEntries + 1, 0};
  return IndexedConversionSummary{conversion->indexed.entries.size(), conversion->soft};
}

ActionResult PaintLayerCommands::convert_to_indexed(const Uuid& id) {
  return edit_paint_layers({id}, "Convert to Indexed Color", [](PaintLayerIntent& layer) -> std::string {
    if (layer.indexed) return "The layer already uses Indexed Color";
    if (layer.floating) return "Apply the pixel transform first";
    auto conversion = index_paint_tiles(layer.tiles);
    if (!conversion) return "Too many colors for Indexed Color";
    layer.indexed = std::move(conversion->indexed);
    layer.tiles.clear();
    return {};
  });
}

// Flatten: the pixels as currently shown (linked swatch colors and keyed colors at
// this frame) become ordinary pixels; entry links and color tracks go with them.
ActionResult PaintLayerCommands::flatten_indexed(const Uuid& id) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Flatten requires an idle document");
  const auto* layer = editor_.session_.document.raster.find_paint_layer(id);
  const auto pixels = paint_layer_pixels(id);
  if (!layer || !layer->indexed || !pixels) return failure("Select a Paint Layer using Indexed Color");
  if (editor_.session_.document.effective_lock(id, LockScope::full_branch)) return failure("The Paint Layer is locked");
  Document candidate = editor_.session_.document;
  std::vector<AnimationPropertyAddress> addresses;
  for (const auto& entry : layer->indexed->entries) addresses.push_back({id, paint_index_color_property(entry.id)});
  std::vector<AnimationPropertyAddress> linked;
  for (const auto& address : addresses) if (swatch_link(candidate, address)) linked.push_back(address);
  if (!linked.empty()) (void)candidate.swatches.unlink_swatch(linked);
  for (const auto& address : addresses)
    if (const auto* track = candidate.find_container_animation_track(id, address.property))
      if (!candidate.delete_animation_track(track->id)) return failure("Indexed Color animation could not be removed");
  auto value = *candidate.raster.find_paint_layer(id);
  value.indexed.reset();
  value.tiles = *pixels;
  if (!candidate.raster.replace_paint_layer(id, std::move(value))) return failure("Flatten was rejected");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Flatten Indexed Color", before);
  return {true, {}};
}

ActionResult PaintLayerCommands::select_index_entry(const Uuid& id, const Uuid& entry) {
  const auto* layer = editor_.session_.document.raster.find_paint_layer(id);
  if (!layer || !layer->indexed) return failure("Select a Paint Layer using Indexed Color");
  const auto found = std::ranges::find(layer->indexed->entries, entry, &PaintColorEntry::id);
  if (found == layer->indexed->entries.end()) return failure("The color no longer exists");
  auto mask = paint_index_entry_mask(*layer->indexed, std::uint16_t(found - layer->indexed->entries.begin() + 1));
  if (mask.empty()) return failure("No pixels use this color");
  return set_pixel_selection(id, std::move(mask), "Select Pixels Using Color");
}

}  // namespace vecto::core
