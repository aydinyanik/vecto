// Edit › Copy, Cut and Paste of selected pixels (docs/features/painting-and-animation.md).
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <optional>
#include <utility>

namespace vecto::core {
namespace {

struct CopiedPixels final {
  PaintTileMap tiles;
  Uuid source;            // the layer they were copied from
  AffineTransform world;  // that layer's local space to world, when copied
  double density{1};
  PaintPixelFormat format{};
  PaintResampling resampling{};
  std::string name;
};

// The process's copied pixels, so any open project pastes them. Never saved.
std::optional<CopiedPixels>& copied_pixels() {
  static std::optional<CopiedPixels> copied;
  return copied;
}

}  // namespace

bool PaintLayerCommands::has_copied_pixels() noexcept { return copied_pixels().has_value(); }

ActionResult PaintLayerCommands::copy_selected_pixels() {
  const auto target = pixel_selection_target();
  const auto* mask = target ? pixel_selection_for(*target) : nullptr;
  if (!mask) return {false, "Select pixels on a Paint Layer first"};
  const auto* layer = editor_.session_.document.raster.find_paint_layer(*target);
  if (!layer) return {false, "Select pixels on a Paint Layer first"};
  if (layer->indexed) return {false, "Copy: convert the Indexed Color layer back to colors first"};
  const auto world = editor_.session.evaluated_document().world_matrix(*target);
  if (!world) return {false, "Copy: the Paint Layer's placement is singular"};
  PaintTileMap tiles;
  try {
    tiles = lift_selected_pixels(*layer, *mask);
  } catch (const std::exception& error) {
    return {false, error.what()};
  }
  if (tiles.empty()) return {false, "Nothing to copy: the selected pixels are transparent"};
  copied_pixels() = CopiedPixels{std::move(tiles), *target, *world, layer->density, layer->format, layer->resampling,
                                 layer->name};
  return {true, {}};
}

ActionResult PaintLayerCommands::cut_selected_pixels() {
  if (const auto target = pixel_selection_target(); target && editor_.session_.document.paint_alpha_protected(*target))
    return {false, "Protect Alpha is on: cutting pixels would change this layer's transparency. Copy them instead"};
  auto previous = copied_pixels();
  if (auto copied = copy_selected_pixels(); !copied.ok) return copied;
  const auto target = pixel_selection_target();
  const auto selected = *pixel_selection_for(*target);
  auto result = edit_paint_layers({*target}, "Cut Pixels", [&](PaintLayerIntent& layer) -> std::string {
    try {
      layer.tiles = erase_selected_pixels(layer, selected);
      return {};
    } catch (const std::exception& error) {
      return error.what();
    }
  });
  // A cut that erased nothing leaves the clipboard as it was.
  if (!result.ok) copied_pixels() = std::move(previous);
  return result;
}

ActionResult PaintLayerCommands::paste_pixels() {
  const auto& copied = copied_pixels();
  if (!copied) return {false, "No pixels have been copied"};
  const auto& document = editor_.session_.document;
  // Above the selected object, or above the layer they came from.
  auto anchor = editor_.session_.selection.primary;
  if (!anchor && document.raster.find_paint_layer(copied->source)) anchor = copied->source;
  if (!anchor) return {false, "Select an object to paste the pixels above"};
  PaintLayerIntent layer;
  layer.name = copied->name + " Copy";
  layer.density = copied->density;
  layer.format = copied->format;
  layer.resampling = copied->resampling;
  layer.tiles = copied->tiles;
  // Beside its unmoved source the copy takes the source's exact transform, so its
  // pixels land on the same grid; anywhere else it keeps its world placement.
  std::optional<AffineTransform> world = copied->world;
  const auto* source = document.raster.find_paint_layer(copied->source);
  const auto source_world = source ? editor_.session.evaluated_document().world_matrix(copied->source) : std::nullopt;
  if (source && source_world && *source_world == copied->world && document.parent_of(copied->source) == document.parent_of(*anchor) &&
      document.owning_artboard(copied->source) == document.owning_artboard(*anchor)) {
    layer.transform = source->transform;
    world.reset();
  }
  return place_layer_above(*anchor, std::move(layer), world, "Paste Pixels", true);
}

}  // namespace vecto::core
