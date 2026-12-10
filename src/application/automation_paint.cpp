#include "vecto/core/automation_paint.hpp"
#include "vecto/core/cryptomatte.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/live_paint.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/pattern_paint_wrap.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

// API-021: describe of Paint Layers, Live Fill groups and Masks, Paint Layer creation through API-006's flow, and
// the Mask structure commands over explicit IDs (docs/slices/API-021-paint-fill.md).
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
PixelRect tile_extent(const PaintLayerIntent& layer) {
  PixelRect extent;
  const auto unite = [&](const PaintTileKey& key) {
    extent = unite_pixel_rects(extent, {key.x * kPaintTileSize, key.y * kPaintTileSize, kPaintTileSize, kPaintTileSize});
  };
  for (const auto& [key, tile] : layer.tiles) unite(key);
  if (layer.indexed)
    for (const auto& [key, tile] : layer.indexed->tiles) unite(key);
  return extent;
}
// A Fill, Stroke, FX or FX Group of `owner`'s Styles by its existing ID (MaskCommands::can_add's search order).
std::optional<Uuid> style_component(const Document& document, const Uuid& owner, const std::string& text) {
  const auto* appearance = document.appearance.appearance_of(owner);
  if (!appearance) return std::nullopt;
  for (const auto& entry : appearance->base_entries)
    if (entry.id.text() == text) return entry.id;
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
    if (!definition) continue;
    for (const auto& entry : definition->entries)
      if (entry.id.text() == text) return entry.id;
    for (const auto& effect : definition->effects)
      if (effect.id.text() == text) return effect.id;
  }
  return std::nullopt;
}
}  // namespace

PaintDescribeResult AutomationCommands::describe_paint(std::span<const std::string> targets) const {
  PaintDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kPaintTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Name 1 to 16 targets"};
    return result;
  }
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  for (const auto& saved : document.saved_pixel_selections()) result.saved_selections.emplace_back(saved.id, saved.name);
  std::vector<Uuid> ids;
  for (const auto& text : targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) result.refused.push_back({text, {}, "not_found"});
    else if (std::ranges::find(ids, found->second) != ids.end()) result.refused.push_back({text, {}, "duplicate"});
    else ids.push_back(found->second);
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown targets; nothing was described"};
    return result;
  }
  for (const auto& id : ids) {
    PaintDescription entry;
    entry.id = id;
    if (const auto* object = document.object_of(id)) entry.fill_reference = object->fill_reference;
    if (const auto* layer = document.raster.find_paint_layer(id)) {
      entry.kind = PaintTargetKind::paint_layer;
      entry.format = layer->format;
      entry.density = layer->density;
      entry.resampling = layer->resampling;
      entry.indexed = layer->indexed.has_value();
      entry.seamless = paint_layer_pattern_wrap(document, id).has_value();
      entry.tiles = layer->tiles.size() + (layer->indexed ? layer->indexed->tiles.size() : 0);
      entry.pixel_bounds = tile_extent(*layer);
      entry.liquify_snapshot = editor_.paint_layers.has_liquify_snapshot(layer->id);
      if (const auto sublayers = editor_.paint_layers.drawing_sublayers(id); sublayers.lines != sublayers.areas) {
        entry.lines = sublayers.lines;
        entry.areas = sublayers.areas;
      }
      // The selection is document-wide: report it on this layer's own grid.
      if (const auto* selection = editor_.paint_layers.pixel_selection_for(id)) {
        entry.selection_active = true;
        entry.selection_bounds = selection->bounds();
      } else if (session.pixel_selection.layer == id && !session.pixel_selection.mask.empty()) {
        entry.selection_bounds = session.pixel_selection.mask.bounds();  // retained for Reselect
      }
    } else if (const auto* group = document.find_group(id); group && group->live_paint) {
      entry.kind = PaintTargetKind::live_paint;
      entry.gap = group->live_paint->gap;
      entry.expand = group->live_paint->expand;
      entry.fill_count = group->live_paint->fills.size();
      for (const auto& fill : group->live_paint->fills) {
        if (entry.fills.size() == kPaintDescribedFills) break;
        entry.fills.push_back({fill.id, fill.color});
      }
    } else if (const auto* mask = document.masks.find(id)) {
      entry.kind = PaintTargetKind::mask;
      entry.parent = document.parent_of(id);
      entry.source = mask->source;
      entry.component = mask->component;
      entry.link = mask->link;
      entry.follow = std::string(mask_follow_name(mask->follow));
      entry.source_visible = editor_.masks.source_visible({id});
      entry.mask = mask->mask;
      entry.mattes = mask_settings_owner(document, *mask).mattes;
      if (const auto matte_layer = editor_.masks.cryptomatte_layer(editor_.evaluation_.evaluator().scene(), id)) {
        const auto& data = *matte_layer->data;
        entry.cryptomatte_layer = data.layer;
        entry.cryptomatte_object_count = data.manifest.empty() ? data.ids.size() - 1 : data.manifest.size();
        for (std::size_t n = 0; n < data.manifest.size() && n < kMaskDescribedObjects; ++n)
          entry.cryptomatte_objects.push_back(data.manifest[n].first);
        for (std::size_t n = 1; data.manifest.empty() && n < data.ids.size() && n <= kMaskDescribedObjects; ++n)
          entry.cryptomatte_objects.push_back(cryptomatte_id_text(data.ids[n]));
      }
    }
    result.targets.push_back(std::move(entry));
  }
  return result;
}

HierarchyReceipt AutomationCommands::create_paint_layer(const AutomationState& expected, const CreateRequest& context) {
  return create_in_context(expected, context, false,
                           [&](CreationMode mode) { return editor_.paint_layers.create_paint_layer(mode); });
}

PaintEditReceipt AutomationCommands::edit_masks(const AutomationState& expected, const MaskEditRequest& request) {
  auto& session = editor_.session_;
  PaintEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.targets.empty() || request.targets.size() > kPaintTargets)
    return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 16 targets"});
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  for (const auto& text : request.targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { receipt.refused.push_back({text, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { receipt.refused.push_back({text, {}, "duplicate"}); continue; }
    const auto id = found->second;
    ids.push_back(id);
    const bool needs_mask = request.kind == MaskEditKind::source_visible || request.kind == MaskEditKind::place ||
                            request.kind == MaskEditKind::make_unique || request.kind == MaskEditKind::pick_matte;
    if (needs_mask && !document.masks.find(id)) receipt.refused.push_back({text, {}, "not_applicable"});
    else if (request.kind == MaskEditKind::make_unique && !document.masks.find(id)->link)
      receipt.refused.push_back({text, {}, "not_applicable"});
    else if (document.effective_lock(id, LockScope::selection)) receipt.refused.push_back({text, {}, "locked"});
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  // A component (FX, FX Group, Fill or Stroke) of the owner's Styles, by its existing ID.
  std::optional<Uuid> component;
  if (!request.component.empty()) {
    const auto parent = nodes.find(request.parent);
    if (request.kind == MaskEditKind::place && parent != nodes.end())
      component = style_component(document, parent->second, request.component);
    for (const auto& id : ids)
      if (request.kind == MaskEditKind::add && !component) component = style_component(document, id, request.component);
    if (!component) return finish(LifecycleRefusal{"not_found", "Unknown component " + request.component});
  }
  const auto selection = session.selection;
  const auto history = session.history_revision;
  std::unordered_set<Uuid> before;
  for (const auto& id : document.visible_order()) before.insert(id);
  ActionResult result{true, {}};
  switch (request.kind) {
    case MaskEditKind::create:
      // Create Mask acts on the selection: the sources become its context (API-008's pattern).
      session.selection.ordered = ids;
      session.selection.primary = ids.back();
      session.selection.range_anchor = session.selection.primary;
      session.selection.view_nodes.clear();
      result = editor_.masks.create_from_selection();
      break;
    case MaskEditKind::add:
      for (const auto& id : ids)
        if (!editor_.masks.can_add(id, component))
          return finish(LifecycleRefusal{"not_applicable", "This object or component cannot receive a Mask"});
      result = editor_.masks.add(ids, component);
      break;
    case MaskEditKind::source_visible:
      result = editor_.masks.set_source_visible(ids, request.visible);
      break;
    case MaskEditKind::place: {
      const auto parent = nodes.find(request.parent);
      if (parent == nodes.end()) return finish(LifecycleRefusal{"not_found", "Unknown parent " + request.parent});
      const auto* board = document.owning_artboard(parent->second);
      const auto* children = document.children_of(parent->second);
      if (!board || !children) return finish(LifecycleRefusal{"not_applicable", "The parent cannot hold Masks"});
      if (document.effective_lock(parent->second, LockScope::hierarchy))
        return finish(LifecycleRefusal{"locked", "The parent is locked"});
      const auto index = request.index.value_or(children->size());
      if (index > children->size()) return finish(LifecycleRefusal{"out_of_range", "index is past the parent's children"});
      result = editor_.masks.place(ids, HierarchyTarget{board->id, parent->second, index}, component, request.mode);
      break;
    }
    case MaskEditKind::make_unique:
      result = editor_.masks.make_unique(ids);
      break;
    case MaskEditKind::pick_matte: {
      for (const auto& id : ids)
        if (effective_mask_settings(document, *document.masks.find(id)).interpretation != MaskInterpretation::cryptomatte)
          return finish(LifecycleRefusal{"not_applicable", "Every target needs the Cryptomatte interpretation"});
      auto name = request.matte;
      if (request.point) {
        const auto picked = editor_.masks.cryptomatte_name_at(editor_.evaluation_.evaluator().scene(), ids.front(),
                                                               *request.point);
        if (!picked) return finish(LifecycleRefusal{"not_found", "No Cryptomatte object lies at that point"});
        name = *picked;
      }
      if (name.empty()) return finish(LifecycleRefusal{"invalid_request", "Name an object (matte) or a point"});
      result = editor_.masks.pick_matte(ids, name, request.pick);
      break;
    }
  }
  const bool recorded = session.history_revision != history;
  if (!result.ok || !recorded) {
    session.selection = selection;  // a refused command, or one that changed nothing: the caller's selection stays
    if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
    receipt.committed = true;
    return finish();
  }
  if (session.selection != selection) ++session.selection_intent_generation;
  for (const auto& id : session.document.visible_order())
    if (!before.contains(id)) receipt.created.push_back(id);
  receipt.committed = true;
  receipt.history_recorded = true;
  receipt.label = std::string(editor_.session.undo_label());
  receipt.message = result.message;
  receipt.selection = session.selection.ordered;
  return finish();
}

}  // namespace vecto::core
