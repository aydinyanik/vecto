// Refine Edge's document outputs (docs/features/painting-and-animation.md):
// New Paint Layer, Paint Field and Mask. Their authored properties animate
// like any Paint Layer, Paint Field or Mask.
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/paint_layer_commands.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, "Refine Edge: " + std::move(message)}; }
}  // namespace

ActionResult PaintLayerCommands::add_refined_layer(const Uuid& layer, PaintTileMap pixels) {
  if (pixels.empty()) return failure("nothing is selected on visible pixels");
  const auto* source = editor_.session_.document.raster.find_paint_layer(layer);
  if (!source) return failure("the Paint Layer is unavailable");
  return add_layer_above(layer, std::move(pixels), source->name + " Refined", "Refine Edge to New Paint Layer");
}

ActionResult PaintLayerCommands::add_selection_field(const Uuid& layer, PaintFieldGrid field, bool mask_layer) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("finish the active edit first");
  if (field.empty()) return failure("the refined selection is empty");
  if (!valid_paint_field_grid(field)) return failure("the selection is too large for a Paint Field");
  Document candidate = editor_.session_.document;
  const auto* source = candidate.raster.find_paint_layer(layer);
  const auto* board = candidate.owning_artboard(layer);
  if (!source || !board) return failure("the Paint Layer is unavailable");
  const auto name = source->name;
  const auto transform = source->transform;
  const auto parent = candidate.parent_of(layer);
  const auto* siblings = parent ? candidate.children_of(*parent) : &board->children;
  const auto found = siblings ? std::ranges::find(*siblings, layer) : std::vector<Uuid>::const_iterator{};
  if (!siblings || found == siblings->end()) return failure("the hierarchy changed");
  // The Field shares the layer's placement, so its local space is the layer's.
  const auto index = std::size_t(found - siblings->begin()) + 1;
  const auto board_id = board->id;
  const auto id = candidate.create_field(FieldKind::paint, HierarchyTarget{board_id, parent, index}, transform);
  const auto* created = id.empty() ? nullptr : candidate.find_field(id);
  if (!created) return failure("a Paint Field cannot be added to a locked parent");
  auto painted = *created;
  painted.name = name + (mask_layer ? " Mask" : " Selection");
  painted.paint_grid = std::move(field);
  if (!candidate.replace_field(id, std::move(painted))) return failure("the Paint Field was rejected");
  std::vector<Uuid> selected{id};
  if (mask_layer) {
    const auto* children = candidate.children_of(layer);
    if (!children) return failure("this Paint Layer cannot receive a Mask");
    MaskObjectIntent mask;
    mask.name = name + " Mask";
    mask.source = id;
    const auto mask_id = candidate.masks.create({board_id, layer, children->size()}, std::move(mask));
    const auto* placed = mask_id.empty() ? nullptr : candidate.masks.find(mask_id);
    const auto world = placed ? candidate.world_matrix(mask_id) : std::nullopt;
    if (!placed || !world) return failure("the Mask could not be attached");
    // Anchored at its world transform, so Follow parent starts aligned.
    auto anchored = *placed;
    anchored.anchor = *world;
    if (!candidate.masks.replace(std::move(anchored))) return failure("the Mask could not be attached");
    selected = {layer};
  }
  if (!candidate.finite()) return failure("the result was rejected without mutation");
  return editor_.structural_action(mask_layer ? "Refine Edge to Mask" : "Refine Edge to Paint Field", [&] {
    editor_.session_.document = std::move(candidate);
    // A Mask keeps the Paint Layer selected so painting continues there.
    editor_.session_.selection.ordered = selected;
    editor_.session_.selection.primary = selected.back();
    return true;
  });
}

}  // namespace vecto::core
