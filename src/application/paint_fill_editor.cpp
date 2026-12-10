#include "paint_indexed_edit.hpp"
#include "vecto/core/paint_alpha_protect.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"

#include <algorithm>

// Fill tool commands (docs/features/fill.md): the Fill Reference flag, where a
// fill lands and what bounds it, and committing a filled region.
namespace vecto::core {
namespace {
bool flagged(const Document& document, const Uuid& id) {
  const auto* object = document.object_of(id);
  return object && object->fill_reference;
}

// The drawing (direct child of a Drawing Layer) containing `id`, if any.
std::optional<Uuid> drawing_of(const Document& document, const Uuid& id) {
  for (std::optional<Uuid> cursor = id; cursor; cursor = document.parent_of(*cursor)) {
    const auto parent = document.parent_of(*cursor);
    const auto* group = parent ? document.find_group(*parent) : nullptr;
    if (group && group->drawing_sheet) return cursor;
  }
  return std::nullopt;
}
}  // namespace

ActionResult PaintLayerCommands::set_fill_reference(const std::vector<Uuid>& ids, bool value) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return {false, "Fill Reference requires an idle, open document"};
  if (ids.empty()) return {false, "Select the layers to use as Fill Reference"};
  Document candidate = editor_.session_.document;
  if (!candidate.set_fill_reference(ids, value)) return {true, {}};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history(value ? "Set Fill Reference" : "Clear Fill Reference", before);
  return {true, {}};
}

// The selected layer, except that a Fill Reference (line art) layer hands the
// fill to the nearest unflagged Paint Layer below it in the same parent: a
// drawing's Color sublayer under its Lines.
std::optional<Uuid> PaintLayerCommands::fill_target() const {
  const auto& document = editor_.session_.document;
  if (!editor_.session_.document_open || editor_.session_.selection.ordered.size() != 1 || !editor_.session_.selection.primary)
    return {};
  auto target = editor_.drawing_layers.exposed_paint_target(*editor_.session_.selection.primary);
  if (!target) return {};
  if (flagged(document, *target))
    if (const auto parent = document.parent_of(*target))
      if (const auto* siblings = document.children_of(*parent)) {
        const auto at = std::ranges::find(*siblings, *target);
        for (auto it = std::make_reverse_iterator(at); it != siblings->rend(); ++it)
          if (document.raster.find_paint_layer(*it) && !flagged(document, *it)) { target = *it; break; }
      }
  if (document.effective_lock(*target, LockScope::full_branch) || !editor_.session.evaluated_document().effective_visibility(*target))
    return {};
  return target;
}

// Fill Reference objects that bound fills on `target`: those in the target's own
// drawing, and those outside every Drawing Layer. Line art of other drawings and
// other Drawing Layers never blocks a fill.
std::vector<Uuid> PaintLayerCommands::fill_references(const Uuid& target) const {
  const auto& document = editor_.session_.document;
  const auto own = drawing_of(document, target);
  std::vector<Uuid> roots;
  const auto visit = [&](const auto& self, const Uuid& node, bool in_drawing_layer) -> void {
    const auto* group = document.find_group(node);
    if (flagged(document, node) && (!in_drawing_layer || drawing_of(document, node) == own)) {
      roots.push_back(node);
      return;
    }
    if (const auto* children = document.children_of(node))
      for (const auto& child : *children) self(self, child, in_drawing_layer || (group && group->drawing_sheet));
  };
  for (const auto& board : document.artboards())
    for (const auto& child : board.children) visit(visit, child, false);
  return roots;
}

ActionResult PaintLayerCommands::fill_paint_layer(const Uuid& layer, const PaintFillRegion& region, const PaintPixel& color,
                                                  bool behind_lines, PaintFillTarget target, const Uuid& swatch) {
  if (region.empty()) return {false, "Nothing to fill here"};
  const auto* selection = pixel_selection_for(layer);
  const std::optional<PixelMask> clip = selection ? std::optional{*selection} : std::nullopt;
  if (const auto* value = editor_.session_.document.raster.find_paint_layer(layer); value && value->indexed) {
    // Indexed Color: the region takes an entry, which may link to the swatch.
    if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
      return {false, "Editing Paint Layers requires an idle, open document"};
    if (editor_.session_.document.effective_lock(layer, LockScope::full_branch)) return {false, "Paint Layer is locked"};
    Document candidate = editor_.session_.document;
    if (auto error = write_indexed_fill(candidate, editor_.session.evaluated_document(), layer, region, color,
                                        behind_lines, target, swatch, clip ? &*clip : nullptr);
        !error.empty())
      return {false, std::move(error)};
    if (candidate == editor_.session_.document) return {true, {}};
    const auto before = editor_.snapshot();
    editor_.session_.document = std::move(candidate);
    editor_.evaluate();
    editor_.push_history("Fill", before);
    return {true, {}};
  }
  const bool protect = editor_.session_.document.paint_alpha_protected(layer);
  return edit_paint_layers({layer}, "Fill", [&](PaintLayerIntent& value) -> std::string {
    try {
      auto filled = fill_paint_pixels(value, region, color, behind_lines, clip ? &*clip : nullptr, target);
      value.tiles = protect ? protect_paint_alpha(value.tiles, filled) : std::move(filled);
      return {};
    } catch (const std::exception& error) {
      return error.what();
    }
  });
}

// Inside an open transaction: one gesture (a click, a drag across regions or a
// lasso) streams its fills and commits them as one undo step.
ActionResult PaintLayerCommands::stream_fill(const Uuid& layer, const PaintFillRegion& region, const PaintPixel& color,
                                             bool behind_lines, PaintFillTarget target, const Uuid& swatch) {
  const auto* value = editor_.session_.document.raster.find_paint_layer(layer);
  if (!value) return {false, "Paint Layer is unavailable"};
  if (region.empty()) return {true, {}};
  if (value->indexed) {
    if (!editor_.session_.transaction) return {false, "Filling requires an active transaction"};
    if (editor_.session_.document.effective_lock(layer, LockScope::full_branch)) return {false, "Paint Layer is locked"};
    if (auto error = write_indexed_fill(editor_.session_.document, editor_.session.evaluated_document(), layer,
                                        region, color, behind_lines, target, swatch, pixel_selection_for(layer));
        !error.empty())
      return {false, std::move(error)};
    editor_.evaluation_.set_quality(EvaluationQuality::interactive);
    editor_.evaluate();
    return {true, {}};
  }
  try {
    auto filled = fill_paint_pixels(*value, region, color, behind_lines, pixel_selection_for(layer), target);
    if (editor_.session_.document.paint_alpha_protected(layer)) filled = protect_paint_alpha(value->tiles, filled);
    return stream_paint_layer_tiles(layer, std::move(filled));
  } catch (const std::exception& error) {
    return {false, error.what()};
  }
}

ActionResult PaintLayerCommands::stream_line_recolor(const Uuid& layer, PixelRect domain, int x, int y, const PaintPixel& color,
                                                     double tolerance, const Uuid& swatch) {
  const auto* value = editor_.session_.document.raster.find_paint_layer(layer);
  if (!value) return {false, "Paint Layer is unavailable"};
  if (color[3] <= 0.F) return {true, {}};
  const auto* selection = pixel_selection_for(layer);
  if (selection && selection->empty()) return {true, {}};
  if (value->indexed) {
    // The recolored pixels take the ink's entry.
    if (!editor_.session_.transaction) return {false, "Filling requires an active transaction"};
    if (editor_.session_.document.effective_lock(layer, LockScope::full_branch)) return {false, "Paint Layer is locked"};
    auto error = ensure_indexed_entry(editor_.session_.document, editor_.session.evaluated_document(), layer, color,
                                      swatch);
    auto next = *editor_.session_.document.raster.find_paint_layer(layer);
    try {
      if (error.empty())
        error = edit_indexed_pixels(next, [&](const PaintLayerIntent& shown) {
          return recolor_paint_lines(shown, domain, x, y, color, tolerance, selection);
        });
    } catch (const std::exception& failure) {
      error = failure.what();
    }
    if (error.empty() && !editor_.session_.document.raster.replace_paint_layer(layer, std::move(next))) error = "Paint Layer edit was rejected";
    if (!error.empty()) return {false, std::move(error)};
    editor_.evaluation_.set_quality(EvaluationQuality::interactive);
    editor_.evaluate();
    return {true, {}};
  }
  try {
    auto recolored = recolor_paint_lines(*value, domain, x, y, color, tolerance, selection);
    if (editor_.session_.document.paint_alpha_protected(layer)) recolored = protect_paint_alpha(value->tiles, recolored);
    return stream_paint_layer_tiles(layer, std::move(recolored));
  } catch (const std::exception& error) {
    return {false, error.what()};
  }
}

ActionResult PaintLayerCommands::fill_leftovers(const Uuid& layer, const PaintFillWalls& walls, int max_area) {
  const bool protect = editor_.session_.document.paint_alpha_protected(layer);
  return edit_paint_layers({layer}, "Fill Leftovers", [&](PaintLayerIntent& value) -> std::string {
    try {
      if (value.indexed)
        return edit_indexed_pixels(value, [&](const PaintLayerIntent& shown) {
          auto filled = fill_paint_leftovers(shown, walls, max_area);
          return protect ? protect_paint_alpha(shown.tiles, filled) : filled;
        });
      auto filled = fill_paint_leftovers(value, walls, max_area);
      value.tiles = protect ? protect_paint_alpha(value.tiles, filled) : std::move(filled);
      return {};
    } catch (const std::exception& error) {
      return error.what();
    }
  });
}

// The Lines and Color (Areas) sublayers of the drawing holding `layer`: the
// first Fill Reference Paint Layer beside it and the nearest unflagged Paint
// Layer below that. Outside such a drawing both are `layer` itself.
DrawingSublayers PaintLayerCommands::drawing_sublayers(const Uuid& layer) const {
  const auto& document = editor_.session_.document;
  DrawingSublayers out{layer, layer};
  const auto parent = document.parent_of(layer);
  const auto* siblings = parent ? document.children_of(*parent) : nullptr;
  if (!siblings) return out;
  const auto lines = std::ranges::find_if(*siblings, [&](const Uuid& id) {
    return document.raster.find_paint_layer(id) && flagged(document, id);
  });
  if (lines == siblings->end()) return out;
  for (auto it = std::make_reverse_iterator(lines); it != siblings->rend(); ++it)
    if (document.raster.find_paint_layer(*it) && !flagged(document, *it)) return {*lines, *it};
  return out;
}

}  // namespace vecto::core
