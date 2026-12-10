#include "vecto/core/editor_core.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/physics_force.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }

const GroupIntent* drawing_group(const Document& document, const Uuid& id) {
  const auto* group = document.find_group(id);
  return group && group->drawing_sheet ? group : nullptr;
}

// Nearest Drawing Layer that is `id` or one of its ancestors.
std::optional<Uuid> owning_drawing_layer(const Document& document, const Uuid& id) {
  for (std::optional<Uuid> cursor = id; cursor; cursor = document.parent_of(*cursor))
    if (drawing_group(document, *cursor)) return cursor;
  return std::nullopt;
}

// The direct child of `layer` that is `id` or contains it.
std::optional<Uuid> drawing_of(const Document& document, const Uuid& layer, const Uuid& id) {
  for (std::optional<Uuid> cursor = id; cursor; cursor = document.parent_of(*cursor))
    if (document.parent_of(*cursor) == layer) return cursor;
  return std::nullopt;
}

// New cels omit vector artwork. Count siblings of the same kind so removing a
// vector child cannot redirect the active Paint Layer to a different sublayer.
using SublayerPath = std::vector<std::pair<NodeKind, std::size_t>>;
SublayerPath index_path(const Document& document, const Uuid& drawing, const Uuid& id) {
  SublayerPath path;
  for (auto cursor = id; cursor != drawing;) {
    const auto parent = document.parent_of(cursor);
    const auto* siblings = parent ? document.children_of(*parent) : nullptr;
    const auto kind = document.node_kind(cursor);
    if (!siblings || !kind) return {};
    const auto at = std::ranges::find(*siblings, cursor);
    path.emplace_back(*kind, std::size_t(std::count_if(siblings->begin(), at,
        [&](const Uuid& sibling) { return document.node_kind(sibling) == kind; })));
    cursor = *parent;
  }
  std::ranges::reverse(path);
  return path;
}

std::optional<Uuid> follow_path(const Document& document, Uuid node, const SublayerPath& path) {
  for (const auto& [kind, index] : path) {
    const auto* children = document.children_of(node);
    if (!children) return std::nullopt;
    auto remaining = index;
    std::optional<Uuid> found;
    for (const auto& child : *children) {
      if (document.node_kind(child) != kind) continue;
      if (remaining == 0) { found = child; break; }
      --remaining;
    }
    if (!found) return std::nullopt;
    node = *found;
  }
  return node;
}

// A drawing's Lines sublayer (a Fill Reference Paint Layer) is preferred over
// its Color sublayer, which comes first in draw order.
std::optional<Uuid> first_paint_layer(const Document& document, const Uuid& root, double frame) {
  if (document.raster.find_paint_layer(root)) return root;
  if (const auto* layer = drawing_group(document, root)) {
    const auto exposed = exposed_drawing(*drawing_sheet_for_edit(document, layer->id), frame);
    return !exposed.text().empty() && document.parent_of(exposed) == root
        ? first_paint_layer(document, exposed, frame) : std::nullopt;
  }
  if (const auto* children = document.children_of(root)) {
    for (const auto& child : *children)
      if (const auto* object = document.object_of(child);
          object && object->fill_reference && document.raster.find_paint_layer(child)) return child;
    for (const auto& child : *children)
      if (const auto found = first_paint_layer(document, child, frame)) return found;
  }
  return std::nullopt;
}

// Creates an empty drawing that keeps the template's Paint Layer/Group sublayer
// structure; vector artwork is not copied. Returns the new drawing's ID.
Uuid create_skeleton(Document& candidate, const Uuid& source, const HierarchyTarget& target, std::string name) {
  if (const auto* paint = candidate.raster.find_paint_layer(source)) {
    PaintLayerIntent value;
    value.name = std::move(name); value.transform = paint->transform;
    value.density = paint->density; value.format = paint->format;
    value.fill_reference = paint->fill_reference;
    return candidate.raster.create_paint_layer(target, std::move(value));
  }
  // Copy before creating: creation may reallocate the group storage.
  const auto* group = candidate.find_group(source);
  const auto transform = group ? group->transform : TransformIntent{};
  const auto children = group ? group->children : std::vector<Uuid>{};
  const bool reference = group && group->fill_reference;
  const auto id = candidate.create_group(target, transform, std::move(name));
  if (id.text().empty() || (reference && !candidate.set_fill_reference({id}, true))) return id;
  std::size_t index{};
  for (const auto& child : children) {
    if (!candidate.raster.find_paint_layer(child) && !candidate.find_group(child)) continue;
    const auto* object = candidate.object_of(child);
    if (create_skeleton(candidate, child, {target.artboard, id, index}, object ? object->name : "Layer").text().empty())
      return {};
    ++index;
  }
  return id;
}

std::string drawing_name(const GroupIntent& layer) { return "Drawing " + std::to_string(layer.children.size() + 1); }

bool layer_locked(const Document& document, const Uuid& layer) {
  return document.effective_lock(layer, LockScope::hierarchy) || document.effective_lock(layer, LockScope::full_branch);
}

// Exposes `drawing` on `sheet`, the sheet of `layer` in `document`.
std::string expose_sheet(const Document& document, DrawingSheetIntent& sheet, const Uuid& layer, std::int32_t frame,
                         const Uuid& drawing, std::int32_t length, bool join) {
  if (!drawing.text().empty() && document.parent_of(drawing) != layer) return "The drawing belongs to another Drawing Layer";
  // Xsheet entry in a gap fills it up to the next hold.
  if (const auto next = std::ranges::upper_bound(sheet.exposures, frame, {}, &DrawingExposure::start);
      join && !drawing_exposure_at(sheet, frame) && next != sheet.exposures.end())
    length = next->start - frame;
  const auto [start, end] = drawing_assignment_range(sheet, frame, length);
  if (!assign_drawing_exposure(sheet, start, end, drawing)) return drawing.text().empty() ? "Insert Blank was rejected" : "Expose Drawing was rejected";
  if (join) join_drawing_holds(sheet, start);
  return {};
}

std::string expose_on(Document& candidate, const Uuid& layer, std::int32_t frame, const Uuid& drawing, std::int32_t length,
                      bool join = false) {
  auto sheet = *drawing_sheet_for_edit(candidate, layer);
  if (auto error = expose_sheet(candidate, sheet, layer, frame, drawing, length, join); !error.empty()) return error;
  return candidate.set_drawing_sheet(layer, std::move(sheet));
}

// Adds a drawing to `layer` (empty skeleton or full duplicate of `source`) and
// exposes it from `frame`. Returns the new drawing or empty on failure.
Uuid add_drawing(Document& candidate, const Uuid& layer, const std::optional<Uuid>& source, bool duplicate,
                 std::int32_t frame, std::int32_t length) {
  const auto* group = drawing_group(candidate, layer);
  const auto* board = candidate.owning_artboard(layer);
  if (!group || !board) return {};
  const HierarchyTarget target{board->id, layer, group->children.size()};
  const auto name = drawing_name(*group);
  Uuid id;
  if (duplicate && source) {
    const auto created = candidate.hierarchy.duplicate_hierarchy({*source}, target);
    if (created.size() == 1) id = created.front();
  } else if (source) {
    id = create_skeleton(candidate, *source, target, name);
  } else {
    PaintLayerIntent value; value.name = name;
    id = candidate.raster.create_paint_layer(target, std::move(value));
  }
  if (id.text().empty()) return {};
  auto sheet = *drawing_sheet_for_edit(candidate, layer);
  const auto [start, end] = drawing_assignment_range(sheet, frame, length);
  if (!assign_drawing_exposure(sheet, start, end, id) || !candidate.set_drawing_sheet(layer, std::move(sheet)).empty()) return {};
  return id;
}

// The drawing a new cel copies its structure from: the exposed one, else the
// latest drawing exposed before `frame`, else the last child.
std::optional<Uuid> template_drawing(const Document& document, const GroupIntent& layer, std::int32_t frame) {
  const auto sheet = *drawing_sheet_for_edit(document, layer.id);
  if (const auto exposed = exposed_drawing(sheet, frame); !exposed.text().empty()) return exposed;
  for (auto it = sheet.exposures.rbegin(); it != sheet.exposures.rend(); ++it)
    if (it->start <= frame && !it->drawing.text().empty() && document.parent_of(it->drawing) == layer.id) return it->drawing;
  if (!layer.children.empty()) return layer.children.back();
  return std::nullopt;
}
}  // namespace

std::vector<Uuid> DrawingLayerCommands::selected_drawing_layers() const {
  std::vector<Uuid> layers;
  for (const auto& id : editor_.session_.selection.ordered)
    if (const auto layer = owning_drawing_layer(editor_.session_.document, id); layer && std::ranges::find(layers, *layer) == layers.end())
      layers.push_back(*layer);
  return layers;
}

bool DrawingLayerCommands::drawing_exposed(const Uuid& id) const {
  for (auto cursor = editor_.session_.document.parent_of(id); cursor; cursor = editor_.session_.document.parent_of(*cursor)) {
    const auto* layer = drawing_group(editor_.session_.document, *cursor);
    if (!layer) continue;
    const auto drawing = drawing_of(editor_.session_.document, *cursor, id);
    if (!drawing || exposed_drawing(*drawing_sheet_for_edit(editor_.session_.document, layer->id),
                                    sheet_frame(editor_.session_.document, layer->id)) != *drawing)
      return false;
  }
  return true;
}

std::optional<Uuid> DrawingLayerCommands::exposed_paint_target(const Uuid& selected) const {
  if (drawing_tween_inbetween(selected)) return std::nullopt;  // an in-between is not key cel A
  const auto layer = owning_drawing_layer(editor_.session_.document, selected);
  if (!layer) return editor_.session_.document.raster.find_paint_layer(selected) ? std::optional{selected} : std::nullopt;
  if (!drawing_exposed(*layer)) return std::nullopt;
  const auto exposed = exposed_drawing(*drawing_sheet_for_edit(editor_.session_.document, *layer),
                                       sheet_frame(editor_.session_.document, *layer));
  if (exposed.text().empty() || editor_.session_.document.parent_of(exposed) != *layer) return std::nullopt;
  if (selected != *layer)
    if (const auto drawing = drawing_of(editor_.session_.document, *layer, selected))
      if (const auto mapped = follow_path(editor_.session_.document, exposed, index_path(editor_.session_.document, *drawing, selected));
          mapped && editor_.session_.document.raster.find_paint_layer(*mapped) && drawing_exposed(*mapped)) return mapped;
  return first_paint_layer(editor_.session_.document, exposed, editor_.timeline_.current_frame);
}

void DrawingLayerCommands::follow_drawing_selection() {
  if (editor_.session_.selection.ordered.empty()) return;
  const auto map = [&](const Uuid& id) -> Uuid {
    const auto layer = owning_drawing_layer(editor_.session_.document, id);
    if (!layer || *layer == id) return id;
    const auto drawing = drawing_of(editor_.session_.document, *layer, id);
    const auto exposed = exposed_drawing(*drawing_sheet_for_edit(editor_.session_.document, *layer),
                                         sheet_frame(editor_.session_.document, *layer));
    if (!drawing || exposed.text().empty() || exposed == *drawing || editor_.session_.document.parent_of(exposed) != *layer) return id;
    return follow_path(editor_.session_.document, exposed, index_path(editor_.session_.document, *drawing, id)).value_or(exposed);
  };
  std::vector<Uuid> ordered;
  for (const auto& id : editor_.session_.selection.ordered)
    if (const auto mapped = map(id); std::ranges::find(ordered, mapped) == ordered.end()) ordered.push_back(mapped);
  if (ordered == editor_.session_.selection.ordered) return;
  ++editor_.session_.selection_intent_generation;
  editor_.session_.selection.ordered = std::move(ordered);
  if (editor_.session_.selection.primary) editor_.session_.selection.primary = map(*editor_.session_.selection.primary);
  if (editor_.session_.selection.range_anchor) editor_.session_.selection.range_anchor = map(*editor_.session_.selection.range_anchor);
}

ActionResult DrawingLayerCommands::edit_drawing_layers(std::string label,
    const std::function<std::string(Document&, const Uuid&)>& edit, std::vector<Uuid> layers) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return failure("Drawing commands require an idle, open document");
  if (layers.empty()) layers = selected_drawing_layers();
  else if (!std::ranges::all_of(layers, [&](const Uuid& id) { return drawing_group(editor_.session_.document, id) != nullptr; }))
    return failure("Drawing Layer is unavailable");
  if (layers.empty()) return failure("Select a Drawing Layer or one of its drawings");
  Document candidate = editor_.session_.document;
  for (const auto& layer : layers) {
    if (layer_locked(candidate, layer)) return failure("The Drawing Layer is locked");
    if (const auto error = edit(candidate, layer); !error.empty()) return failure(error);
  }
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  prune_exposure_selection();
  editor_.repair_selection();
  follow_drawing_selection();
  editor_.evaluate();
  editor_.push_history(std::move(label), before);
  return success();
}

ActionResult DrawingLayerCommands::create_drawing_layer(CreationMode mode) {
  if (editor_.session_.text_edit) return failure("Finish editing text before creating a Drawing Layer");
  return editor_.creation.create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr,
                     ForceKind::directional, false, nullptr, nullptr, nullptr, true);
}

ActionResult DrawingLayerCommands::initialize_drawing_layers(Document& candidate, const std::vector<Uuid>& layers) const {
  // Finalize every created group before the shared creation command publishes
  // anything, preserving atomic multi-create, redo, and bounded undo history.
  const auto length = std::max(1, editor_.tools_.drawing_session.exposure);
  for (const auto& id : layers) {
    const auto* created = candidate.find_group(id);
    if (!created) return failure("Drawing Layer creation was rejected");
    auto value = *created;
    value.name = "Drawing Layer";
    value.drawing_sheet.emplace();
    std::int64_t frame = editor_.timeline_.current_frame;
    for (const auto& child : value.children) {
      if (frame < -kDrawingFrameLimit || frame + length > kDrawingFrameLimit ||
          !assign_drawing_exposure(*value.drawing_sheet, std::int32_t(frame), std::int32_t(frame + length), child))
        return failure("Drawing Layer exposures exceed the frame range");
      frame += length;
    }
    const bool empty = value.children.empty();
    if (!candidate.replace_group(id, std::move(value)) ||
        (empty && add_drawing(candidate, id, std::nullopt, false, editor_.timeline_.current_frame, length).text().empty()))
      return failure("Drawing Layer creation was rejected");
  }
  return success();
}

ActionResult DrawingLayerCommands::new_drawing_cel() {
  return edit_drawing_layers("New Cel", [&](Document& candidate, const Uuid& layer) {
    const auto frame = sheet_frame(candidate, layer);
    const auto source = template_drawing(candidate, *drawing_group(candidate, layer), frame);
    return add_drawing(candidate, layer, source, false, frame, editor_.tools_.drawing_session.exposure).text().empty()
        ? std::string{"New Cel was rejected"} : std::string{};
  });
}

// Gives every drawing of the selected Drawing Layers a Color Paint Layer below
// its line art, which becomes Fill Reference. A Paint Layer drawing is wrapped
// in a group, so the drawing's ID moves to the group in the sheet.
ActionResult DrawingLayerCommands::add_color_sublayers() {
  std::vector<std::pair<Uuid, Uuid>> moved;
  const auto result = edit_drawing_layers("Add Color Sublayer", [&](Document& candidate, const Uuid& layer) {
    const auto* board = candidate.owning_artboard(layer);
    if (!board) return std::string{"Drawing Layer is unavailable"};
    const auto artboard = board->id;
    auto sheet = *drawing_sheet_for_edit(candidate, layer);
    const auto drawings = drawing_group(candidate, layer)->children;
    for (std::size_t index = 0; index < drawings.size(); ++index) {
      const auto drawing = drawings[index];
      const auto* paint = candidate.raster.find_paint_layer(drawing);
      if (paint) {
        const auto name = paint->name;
        PaintLayerIntent color;
        color.name = "Color"; color.transform = paint->transform;
        color.density = paint->density; color.format = paint->format;
        const auto group = candidate.create_group({artboard, layer, index}, {}, name);
        if (group.text().empty() || !candidate.hierarchy.move_hierarchy({drawing}, {artboard, group, 0}) ||
            candidate.raster.create_paint_layer({artboard, group, 0}, std::move(color)).text().empty())
          return std::string{"Add Color Sublayer was rejected"};
        auto lines = *candidate.raster.find_paint_layer(drawing);
        lines.name = "Lines";
        lines.fill_reference = true;
        if (!candidate.raster.replace_paint_layer(drawing, std::move(lines))) return std::string{"Add Color Sublayer was rejected"};
        replace_drawing_references(sheet, drawing, group);
        moved.emplace_back(drawing, group);
        continue;
      }
      if (!candidate.find_group(drawing)) continue;
      // A group drawing already holding a Color layer (unflagged paint below flagged art) is left as is.
      const auto children = *candidate.children_of(drawing);
      const auto flagged = [&](const Uuid& child) {
        const auto* object = candidate.object_of(child);
        return object && object->fill_reference;
      };
      if (std::ranges::any_of(children, flagged) && std::ranges::any_of(children, [&](const Uuid& child) {
            return candidate.raster.find_paint_layer(child) && !flagged(child);
          })) continue;
      const auto* first = children.empty() ? nullptr : candidate.raster.find_paint_layer(children.front());
      PaintLayerIntent color;
      color.name = "Color";
      if (first) { color.transform = first->transform; color.density = first->density; color.format = first->format; }
      if (!children.empty()) (void)candidate.set_fill_reference(children, true);
      if (candidate.raster.create_paint_layer({artboard, drawing, 0}, std::move(color)).text().empty())
        return std::string{"Add Color Sublayer was rejected"};
    }
    std::ranges::sort(sheet.roles, {}, [](const DrawingRoleEntry& entry) { return entry.drawing.text(); });
    return candidate.set_drawing_sheet(layer, std::move(sheet));
  });
  if (result.ok)
    for (const auto& [from, to] : moved) std::ranges::replace(editor_.tools_.drawing_session.pinned, from, to);
  return result;
}

ActionResult DrawingLayerCommands::duplicate_drawing_cel() {
  return edit_drawing_layers("Duplicate Cel", [&](Document& candidate, const Uuid& layer) {
    const auto frame = sheet_frame(candidate, layer);
    const auto exposed = exposed_drawing(*drawing_sheet_for_edit(candidate, layer), frame);
    if (exposed.text().empty()) return std::string{"No drawing is exposed at this frame"};
    return add_drawing(candidate, layer, exposed, true, frame, editor_.tools_.drawing_session.exposure).text().empty()
        ? std::string{"Duplicate Cel was rejected"} : std::string{};
  });
}

ActionResult DrawingLayerCommands::clear_drawing_cel() {
  return edit_drawing_layers("Clear Cel", [&](Document& candidate, const Uuid& layer) {
    const auto exposed = exposed_drawing(*drawing_sheet_for_edit(candidate, layer), sheet_frame(candidate, layer));
    if (exposed.text().empty() || candidate.parent_of(exposed) != layer) return std::string{"No drawing is exposed at this frame"};
    if (!candidate.raster.find_paint_layer(exposed) && !candidate.find_group(exposed))
      return std::string{"Clear Cel needs a Paint Layer or group drawing"};
    std::vector<Uuid> artwork;
    const std::function<bool(const Uuid&)> clear = [&](const Uuid& node) {
      if (candidate.effective_lock(node, LockScope::full_branch)) return false;
      if (const auto* paint = candidate.raster.find_paint_layer(node)) {
        if (paint->tiles.empty() && (!paint->indexed || paint->indexed->tiles.empty())) return true;
        auto value = *paint; value.tiles.clear();
        if (value.indexed) value.indexed->tiles.clear();
        return candidate.raster.replace_paint_layer(node, std::move(value));
      }
      if (!candidate.find_group(node)) { artwork.push_back(node); return true; }
      const auto children = *candidate.children_of(node);
      return std::ranges::all_of(children, clear);
    };
    if (!clear(exposed) || (!artwork.empty() && !candidate.erase_nodes(artwork))) return std::string{"Clear Cel was rejected"};
    return std::string{};
  });
}

ActionResult DrawingLayerCommands::insert_drawing_blank() {
  return edit_drawing_layers("Insert Blank", [&](Document& candidate, const Uuid& layer) {
    return expose_on(candidate, layer, sheet_frame(candidate, layer), {}, editor_.tools_.drawing_session.exposure);
  });
}

ActionResult DrawingLayerCommands::remove_drawing_assignment() {
  return edit_drawing_layers("Remove Assignment", [&](Document& candidate, const Uuid& layer) {
    auto sheet = *drawing_sheet_for_edit(candidate, layer);
    const auto index = drawing_exposure_at(sheet, sheet_frame(candidate, layer));
    if (!index) return std::string{"No exposure at this frame"};
    drop_drawing_tween_into(sheet, sheet.exposures[*index].start);
    sheet.exposures.erase(sheet.exposures.begin() + std::ptrdiff_t(*index));
    return candidate.set_drawing_sheet(layer, std::move(sheet));
  });
}

ActionResult DrawingLayerCommands::expose_drawing(const Uuid& drawing) {
  return edit_drawing_layers("Expose Drawing", [&](Document& candidate, const Uuid& layer) {
    return expose_on(candidate, layer, sheet_frame(candidate, layer), drawing, editor_.tools_.drawing_session.exposure);
  });
}

ActionResult DrawingLayerCommands::expose_drawing_at(const Uuid& layer, std::int32_t frame, const Uuid& drawing) {
  return expose_at(drawing.text().empty() ? "Insert Blank" : "Expose Drawing", layer, frame, drawing);
}

ActionResult DrawingLayerCommands::expose_at(std::string label, const Uuid& layer, std::int32_t frame, const Uuid& drawing) {
  return edit_drawing_layers(std::move(label), [&](Document& candidate, const Uuid& id) {
    return expose_on(candidate, id, frame, drawing, editor_.tools_.drawing_session.exposure, true);
  }, {layer});
}

ActionResult DrawingLayerCommands::stream_drawing_at(const Uuid& layer, std::int32_t frame, const Uuid& drawing) {
  auto& transaction = editor_.session_.transaction;
  if (!transaction) return failure("Scrubbing a drawing requires an active transaction");
  // The sheet comes from the transaction's start; the document is the current one,
  // so every step publishes a new revision.
  const auto& before = transaction->before.document;
  if (!drawing_group(before, layer)) return failure("Drawing Layer is unavailable");
  auto sheet = *drawing_sheet_for_edit(before, layer);
  if (const auto error = expose_sheet(before, sheet, layer, frame, drawing, editor_.tools_.drawing_session.exposure, true); !error.empty())
    return failure(error);
  Document candidate = editor_.session_.document;
  if (layer_locked(candidate, layer)) return failure("The Drawing Layer is locked");
  if (auto refusal = candidate.set_drawing_sheet(layer, std::move(sheet)); !refusal.empty()) return failure(std::move(refusal));
  editor_.session_.document = std::move(candidate);
  prune_exposure_selection();
  follow_drawing_selection();
  editor_.evaluate();
  return success();
}

ActionResult DrawingLayerCommands::merge_drawing_holds(const Uuid& layer, std::int32_t frame) {
  return edit_drawing_layers("Merge Holds", [&](Document& candidate, const Uuid& id) {
    auto sheet = *drawing_sheet_for_edit(candidate, id);
    const auto index = drawing_hold_seam(sheet, frame);
    if (!index) return std::string{"Only touching holds of the same drawing merge"};
    sheet.exposures[*index - 1].end = sheet.exposures[*index].end;
    if (sheet.exposures[*index].tween) sheet.exposures[*index - 1].tween = sheet.exposures[*index].tween;
    sheet.exposures.erase(sheet.exposures.begin() + std::ptrdiff_t(*index));
    return candidate.set_drawing_sheet(id, std::move(sheet));
  }, {layer});
}

namespace {
// Gives the exposure at `index` `frames` frames, rippling every later exposure.
bool set_exposure_length(DrawingSheetIntent& sheet, std::size_t index, std::int32_t frames) {
  auto& held = sheet.exposures[index];
  const auto delta = std::int64_t(held.start) + frames - held.end;
  const auto old_end = held.end;
  for (auto& exposure : sheet.exposures) {
    if (exposure.start < old_end) continue;
    exposure.start = std::int32_t(exposure.start + delta);
    exposure.end = std::int32_t(exposure.end + delta);
  }
  held.end = held.start + frames;
  return valid_drawing_sheet(sheet);
}
}  // namespace

ActionResult DrawingLayerCommands::set_drawing_hold(std::int32_t frames) {
  if (frames < 1 || frames > 10000) return failure("Hold length must be 1 to 10000 frames");
  return edit_drawing_layers("Hold Length", [&](Document& candidate, const Uuid& layer) {
    auto sheet = *drawing_sheet_for_edit(candidate, layer);
    const auto index = drawing_exposure_at(sheet, sheet_frame(candidate, layer));
    if (!index) return std::string{"No exposure at this frame"};
    if (!set_exposure_length(sheet, *index, frames)) return std::string{"Hold Length was rejected"};
    return candidate.set_drawing_sheet(layer, std::move(sheet));
  });
}

ActionResult DrawingLayerCommands::set_drawing_exposure_length(const Uuid& layer, std::int32_t start, std::int32_t frames) {
  if (frames < 1 || frames > 10000) return failure("Hold length must be 1 to 10000 frames");
  return edit_drawing_layers("Hold Length", [&](Document& candidate, const Uuid& id) {
    auto sheet = *drawing_sheet_for_edit(candidate, id);
    const auto index = drawing_exposure_at(sheet, start);
    if (!index || sheet.exposures[*index].start != start) return std::string{"The exposure is unavailable"};
    if (!set_exposure_length(sheet, *index, frames)) return std::string{"Hold Length was rejected"};
    return candidate.set_drawing_sheet(id, std::move(sheet));
  }, {layer});
}

ActionResult DrawingLayerCommands::move_drawing_exposure(const Uuid& layer, std::int32_t start, std::int32_t delta, bool copy) {
  if (delta == 0) return success();
  return edit_drawing_layers(copy ? "Reuse Drawing" : "Move Exposure", [&](Document& candidate, const Uuid& id) {
    auto sheet = *drawing_sheet_for_edit(candidate, id);
    const auto index = drawing_exposure_at(sheet, start);
    if (!index || sheet.exposures[*index].start != start) return std::string{"The exposure is unavailable"};
    const auto exposure = sheet.exposures[*index];
    if (!copy) sheet.exposures.erase(sheet.exposures.begin() + std::ptrdiff_t(*index));
    const auto first = std::int64_t(exposure.start) + delta, last = std::int64_t(exposure.end) + delta;
    if (first < -kDrawingFrameLimit || last > kDrawingFrameLimit ||
        !assign_drawing_exposure(sheet, {std::int32_t(first), std::int32_t(last), exposure.drawing, exposure.tween}))
      return std::string{"The exposure cannot move there"};
    return candidate.set_drawing_sheet(id, std::move(sheet));
  }, {layer});
}

ActionResult DrawingLayerCommands::expose_drawings_on(std::int32_t frames) {
  if (frames < 1 || frames > 10000) return failure("Exposure must be 1 to 10000 frames");
  return edit_drawing_layers("Expose On", [&](Document& candidate, const Uuid& layer) {
    auto sheet = *drawing_sheet_for_edit(candidate, layer);
    if (sheet.exposures.empty()) return std::string{"The Drawing Layer has no exposures"};
    auto frame = std::int64_t(sheet.exposures.front().start);
    for (auto& exposure : sheet.exposures) {
      if (frame + frames > kDrawingFrameLimit) return std::string{"Exposures exceed the frame range"};
      exposure.start = std::int32_t(frame); frame += frames; exposure.end = std::int32_t(frame);
    }
    return candidate.set_drawing_sheet(layer, std::move(sheet));
  });
}

ActionResult DrawingLayerCommands::make_drawing_unique() {
  return edit_drawing_layers("Make Unique", [&](Document& candidate, const Uuid& layer) {
    const auto sheet = *drawing_sheet_for_edit(candidate, layer);
    const auto index = drawing_exposure_at(sheet, sheet_frame(candidate, layer));
    if (!index || sheet.exposures[*index].drawing.text().empty()) return std::string{"No drawing is exposed at this frame"};
    const auto [start, end, drawing, tween] = sheet.exposures[*index];
    if (std::ranges::count(sheet.exposures, drawing, &DrawingExposure::drawing) < 2)
      return std::string{"The exposed drawing is already unique"};
    const auto copy = add_drawing(candidate, layer, drawing, true, start, end - start);
    if (copy.text().empty()) return std::string{"Make Unique was rejected"};
    if (!tween) return std::string{};
    // The copy's exposure keeps the tween of the exposure it replaces.
    auto unique = *drawing_sheet_for_edit(candidate, layer);
    if (const auto at = drawing_exposure_at(unique, start)) unique.exposures[*at].tween = tween;
    return candidate.set_drawing_sheet(layer, std::move(unique));
  });
}

ActionResult DrawingLayerCommands::step_to_drawing(std::int32_t direction) {
  if (direction == 0) return success();
  auto layers = selected_drawing_layers();
  if (layers.empty())
    for (const auto& group : editor_.session_.document.groups())
      if (group.drawing_sheet && editor_.session_.document.owning_artboard(group.id) &&
          editor_.session_.document.owning_artboard(group.id)->id == editor_.session_.active_artboard_id) layers.push_back(group.id);
  const auto& timeline = editor_.timeline.active_timeline();
  std::optional<std::int32_t> destination;
  const auto roles = editor_.tools_.drawing_session.flip_roles;
  for (const auto& layer : layers) {
    const auto sheet = *drawing_sheet_for_edit(editor_.session_.document, layer);
    // In Edit Source the sheet is in the clip's own frames: compare there, then go where it plays.
    const bool source = drawing_sheet_edits_source(editor_.session_.document, layer);
    const auto at = sheet_frame(editor_.session_.document, layer);
    for (const auto frame : drawing_change_frames(sheet)) {
      if (direction < 0 ? frame >= at : frame <= at) continue;
      // A role filter stops only where a drawing with an accepted role begins.
      if (roles) {
        const auto drawing = exposed_drawing(sheet, frame);
        if (drawing.text().empty() || !drawing_role_accepted(sheet, drawing, roles)) continue;
      }
      const auto scene = source ? editor_.timeline.scene_frame_for_edit(frame) : frame;
      if (scene < timeline.playback_start || scene > timeline.playback_end || scene == editor_.timeline_.current_frame) continue;
      if (!destination || (direction < 0 ? scene > *destination : scene < *destination)) destination = scene;
    }
  }
  if (!destination) return failure(direction < 0 ? "No previous drawing" : "No next drawing");
  return editor_.timeline.set_current_frame(*destination);
}

ActionResult DrawingLayerCommands::set_drawing_session(const DrawingSessionSettings& settings) {
  const auto unit = [](double v) { return v >= 0 && v <= 1; };
  const auto mask = [](DrawingRoleMask m) { return m < (1u << kDrawingRoleCount); };
  if (settings.exposure < 1 || settings.exposure > 10000 || settings.onion_before < 0 || settings.onion_before > 8 ||
      settings.onion_after < 0 || settings.onion_after > 8 || settings.onion_step < 1 || settings.onion_step > 100 ||
      !unit(settings.onion_before_opacity) || !unit(settings.onion_after_opacity) ||
      std::uint8_t(settings.onion_mode) > std::uint8_t(OnionMode::frames) || !mask(settings.onion_roles) ||
      !mask(settings.flip_roles) || settings.pinned.size() > kMaximumPinnedDrawings ||
      !unit(settings.pinned_opacity))
    return failure("Drawing options are out of range");
  editor_.tools_.drawing_session = settings;
  editor_.evaluation_.evaluator().set_onion(settings);
  editor_.evaluate();
  return success();
}

ActionResult DrawingLayerCommands::prepare_drawing_paint(const Uuid& selected) {
  if (drawing_tween_inbetween(selected)) return failure("This frame is a tween in-between: go to a key cel to draw");
  const auto layer = owning_drawing_layer(editor_.session_.document, selected);
  if (!layer || exposed_paint_target(selected)) return success();
  if (!drawing_exposed(*layer)) return failure("The Drawing Layer is not exposed at this frame");
  const auto exposed = exposed_drawing(*drawing_sheet_for_edit(editor_.session_.document, *layer),
                                       sheet_frame(editor_.session_.document, *layer));
  if (!exposed.text().empty()) return failure("The exposed drawing has no Paint Layer");
  if (!editor_.tools_.drawing_session.auto_create_cel)
    return failure("No drawing is exposed at this frame: add a New Cel or enable Auto-create cel");
  if (!editor_.session_.transaction) return failure("Auto-create cel requires an active paint transaction");
  if (layer_locked(editor_.session_.document, *layer))
    return failure("The Drawing Layer is locked");
  Document candidate = editor_.session_.document;
  // The new cel keeps a template's Paint Layer structure; after vector cels it is a plain Paint Layer.
  const auto frame = sheet_frame(candidate, *layer);
  auto source = template_drawing(candidate, *drawing_group(candidate, *layer), frame);
  if (source && !first_paint_layer(candidate, *source, editor_.timeline_.current_frame)) source.reset();
  if (add_drawing(candidate, *layer, source, false, frame, editor_.tools_.drawing_session.exposure).text().empty())
    return failure("Auto-create cel was rejected");
  editor_.session_.document = std::move(candidate);
  follow_drawing_selection();
  editor_.evaluate();
  return success();
}


std::optional<Uuid> DrawingLayerCommands::vector_drawing_parent() const {
  const auto& document = editor_.session_.document;
  const auto& primary = editor_.session_.selection.primary;
  const auto layer = primary ? owning_drawing_layer(document, *primary) : std::nullopt;
  if (!layer || editor_.perspective.drawing_plane()) return std::nullopt;
  const auto shown = shown_drawing(*drawing_sheet_for_edit(document, *layer), sheet_frame(document, *layer));
  if (shown.text().empty() || document.parent_of(shown) != *layer || !document.find_group(shown)) return layer;
  // The selected group inside the shown drawing, else the drawing.
  for (auto cursor = *primary; cursor != *layer && cursor != shown; cursor = *document.parent_of(cursor))
    if (document.find_group(cursor) && drawing_of(document, *layer, cursor) == shown) return cursor;
  return shown;
}

ActionResult DrawingLayerCommands::prepare_vector_target(Document& candidate, HierarchyTarget& target,
                                                        VectorCelSlot& slot) const {
  slot = {};
  const auto* layer = target.parent ? drawing_group(candidate, *target.parent) : nullptr;
  const auto& primary = editor_.session_.selection.primary;
  if (primary && drawing_tween_inbetween(*primary))
    return failure("This frame is a tween in-between: go to a key cel to draw");
  if (!layer) return success();  // already inside a drawing, or not on a Drawing Layer
  const auto id = layer->id;
  if (layer_locked(candidate, id)) return failure("The Drawing Layer is locked");
  const auto frame = sheet_frame(candidate, id);
  const auto shown = shown_drawing(*drawing_sheet_for_edit(candidate, id), frame);
  const auto index = std::size_t(std::ranges::find(layer->children, shown) - layer->children.begin());
  if (shown.text().empty()) {
    // A blank or gap: the new artwork itself becomes a new cel (place_vector_drawing).
    if (!editor_.tools_.drawing_session.auto_create_cel)
      return failure("No drawing is exposed at this frame: add a New Cel or enable Auto-create Cel");
    slot.new_cel = true;
    target = {target.artboard, id, layer->children.size()};
    return success();
  }
  const auto* paint = candidate.raster.find_paint_layer(shown);
  if (paint && paint->tiles.empty() && (!paint->indexed || paint->indexed->tiles.empty())) {
    // An empty Paint Layer cel is replaced by the new artwork.
    slot.replaces = shown;
    target = {target.artboard, id, index};
    return success();
  }
  // A cel already holding something becomes a Group holding it and the new artwork.
  const auto name = paint ? paint->name : "Drawing " + std::to_string(index + 1);
  const auto cel = candidate.create_group({target.artboard, id, index}, {}, name);
  if (cel.text().empty() || !candidate.hierarchy.move_hierarchy({shown}, {target.artboard, cel, 0}) ||
      (paint && !candidate.rename_node(shown, "Paint")))
    return failure("The cel could not take vector artwork");
  auto sheet = *drawing_sheet_for_edit(candidate, id);
  replace_drawing_references(sheet, shown, cel);
  if (auto refusal = candidate.set_drawing_sheet(id, std::move(sheet)); !refusal.empty()) return failure(std::move(refusal));
  target = {target.artboard, cel, candidate.children_of(cel)->size()};
  return success();
}

ActionResult DrawingLayerCommands::place_vector_drawing(Document& candidate, const Uuid& created,
                                                       const VectorCelSlot& slot) const {
  if (!slot.new_cel && !slot.replaces) return success();
  const auto layer = candidate.parent_of(created);
  if (!layer || !drawing_group(candidate, *layer)) return failure("The new cel is unavailable");
  auto sheet = *drawing_sheet_for_edit(candidate, *layer);
  if (slot.replaces) {
    replace_drawing_references(sheet, *slot.replaces, created);
    if (auto refusal = candidate.set_drawing_sheet(*layer, std::move(sheet)); !refusal.empty()) return failure(std::move(refusal));
    if (!candidate.erase_nodes({*slot.replaces})) return failure("The cel could not be replaced");
    return success();
  }
  const auto [start, end] = drawing_assignment_range(sheet, sheet_frame(candidate, *layer),
                                                     editor_.tools_.drawing_session.exposure);
  if (!assign_drawing_exposure(sheet, start, end, created)) return failure("Auto-create cel was rejected");
  if (auto refusal = candidate.set_drawing_sheet(*layer, std::move(sheet)); !refusal.empty()) return failure(std::move(refusal));
  return success();
}

ActionResult DrawingLayerCommands::expose_new_drawings(Document& candidate, const Document& before) const {
  const auto length = std::max(1, editor_.tools_.drawing_session.exposure);
  for (const auto& group : before.groups()) {
    if (!group.drawing_sheet) continue;
    const auto* now = drawing_group(candidate, group.id);
    if (!now) continue;
    auto sheet = *drawing_sheet_for_edit(candidate, group.id);
    const auto exposed = [&](const Uuid& child) {
      const auto in = [&](const std::vector<DrawingExposure>& list) { return std::ranges::find(list, child, &DrawingExposure::drawing) != list.end(); };
      return in(sheet.exposures) || std::ranges::any_of(sheet.takes, [&](const DrawingTake& take) { return in(take.exposures); });
    };
    std::int32_t frame = sheet_frame(candidate, group.id);
    bool changed{};
    for (const auto& child : now->children) {
      if (std::ranges::find(group.children, child) != group.children.end() || exposed(child)) continue;
      const auto [start, end] = drawing_assignment_range(sheet, frame, length);
      if (!assign_drawing_exposure(sheet, start, end, child)) return failure("The new drawing cannot be exposed at this frame");
      frame = end;
      changed = true;
    }
    if (!changed) continue;
    // Where a clip plays the layer's drawings the paste is refused with the clip's message, like
    // every other edit there; in Edit Source the new drawing goes into the source.
    if (auto refusal = candidate.set_drawing_sheet(group.id, std::move(sheet)); !refusal.empty())
      return failure(std::move(refusal));
  }
  return success();
}

std::int32_t DrawingLayerCommands::sheet_frame(const Document& document, const Uuid& layer) const noexcept {
  return drawing_sheet_frame(document, layer, editor_.timeline_.current_frame);
}

const DrawingSessionSettings& DrawingLayerCommands::drawing_session() const noexcept { return editor_.tools_.drawing_session; }

const std::vector<std::pair<Uuid, AffineTransform>>& DrawingLayerCommands::onion_trace() const noexcept { return editor_.timeline_.onion_trace; }

}  // namespace vecto::core
