#include "layout_editor.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>

namespace vecto::core {
Rect capture_layout_frame(const Document& doc, const Uuid& id) {
  if (layout_of(doc, id)) return evaluate_layout(doc, id).frame;
  if (doc.find_primitive(id) || doc.find_path(id) || doc.raster.find_image(id))
    return layout_intrinsic_frame(doc, id);
  RectangleEvaluator evaluator;
  const auto evaluated = evaluator.evaluate(doc);
  const auto world = doc.world_matrix(id);
  const auto local = world ? inverse(*world) : std::nullopt;
  if (!local) return layout_intrinsic_frame(doc, id);
  std::optional<Rect> result;
  const auto belongs = [&](const Uuid& source) {
    auto owner = std::optional{source};
    while (owner && *owner != id) owner = doc.parent_of(*owner);
    return owner.has_value();
  };
  for (const auto& item : evaluator.scene().items) {
    if ((!belongs(item.source) && !belongs(item.owner)) || !item.path) continue;
    const auto bounds = transformed_bounds(item.path->bounds, compose(*local, item.world_matrix));
    result = result ? united(*result, bounds) : bounds;
  }
  return result.value_or(layout_intrinsic_frame(doc, id));
}

void prepare_layout_enrollment(Document& doc, const std::vector<Uuid>& ids, const HierarchyTarget& target) {
  if (!target.parent || !layout_of(doc, *target.parent)) return;
  for (const auto& id : ids) {
    auto* object = doc.mutable_object_of(id);
    if (!object || object->layout_item.initialized) continue;
    const auto frame = capture_layout_frame(doc, id);
    auto& item = object->layout_item;
    item.initialized = true;
    item.stored_frame = !doc.find_primitive(id) && !doc.find_path(id) &&
        !doc.raster.find_image(id) && !layout_of(doc, id);
    item.frame_x = frame.x; item.frame_y = frame.y;
    item.width = item.frame_width = frame.width; item.height = item.frame_height = frame.height;
  }
}

ActionResult CreationCommands::edit_layout(LayoutEditAction action, std::string_view variant_id, std::string_view name) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit || editor_.session_.selection.ordered.empty())
    return {false, "Select an unlocked Layout or Layout item before editing"};
  const auto before = editor_.snapshot();
  if (action == LayoutEditAction::fit_item_frame) {
    for (const auto& id : editor_.session_.selection.ordered) {
      const auto* object = editor_.session_.document.object_of(id);
      if (!object || !object->layout_item.initialized) continue;
      const auto frame = capture_layout_frame(editor_.session.evaluated_document(), id);
      const auto result = editor_.apply_edits({{"layout_item.stored_frame", true},
          {"layout_item.frame_x", frame.x}, {"layout_item.frame_y", frame.y},
          {"layout_item.frame_width", frame.width}, {"layout_item.frame_height", frame.height}}, {id});
      if (!result.ok) { editor_.restore(before); return result; }
    }
    editor_.evaluate(); editor_.push_history("Fit Item Frame to Content", before);
    return {true, {}};
  }
  if (editor_.session_.selection.ordered.size() != 1) return {false, "Variant structure requires one Layout"};
  const auto id = editor_.session_.selection.ordered.front();
  const auto* source = editor_.session_.document.find_group(id);
  if (!source || !source->layout || editor_.session_.document.effective_lock(id, LockScope::transform))
    return {false, "Select an unlocked Layout"};
  Document candidate = editor_.session_.document;
  auto group = *source;
  auto& layout = *group.layout;
  auto variant = std::ranges::find(layout.variants, variant_id, &LayoutVariant::id);
  std::string copied_from, copied_to;
  if (action == LayoutEditAction::add_variant || action == LayoutEditAction::duplicate_variant) {
    if (layout.variants.size() >= 64) return {false, "A Layout supports up to 64 variants"};
    LayoutVariant next;
    next.settings = layout.settings;
    next.name = name.empty() ? "Variant " + std::to_string(layout.variants.size() + 1) : std::string(name);
    if (action == LayoutEditAction::duplicate_variant) {
      if (variant == layout.variants.end()) return {false, "Select a variant to duplicate"};
      next = *variant; next.name += " Copy"; copied_from = next.id;
    }
    next.id = make_uuid_v7().text();
    copied_to = next.id;
    layout.variants.push_back(std::move(next));
  } else {
    if (variant == layout.variants.end()) return {false, "Select a variant"};
    if (action == LayoutEditAction::rename_variant) {
      if (name.empty()) return {false, "A variant needs a name"};
      variant->name = std::string(name);
    } else if (action == LayoutEditAction::remove_variant) {
      const auto prefix = "layout.variant." + variant->id + ".";
      const auto tracks = candidate.base_animation_tracks();
      for (const auto& track : tracks) if (track.owner == id && track.property.starts_with(prefix))
        if (!candidate.delete_animation_track(track.id)) return {false, "Could not remove variant animation"};
      layout.variants.erase(variant);
    }
  }
  if (!candidate.replace_group(id, std::move(group))) return {false, "Invalid Layout variant"};
  if (!copied_from.empty()) {
    const auto prefix = "layout.variant." + copied_from + ".";
    for (const auto& track : editor_.session_.document.base_animation_tracks()) if (track.owner == id && track.property.starts_with(prefix))
      if (!candidate.paste_animation_track(track, {id, "layout.variant." + copied_to + "." + track.property.substr(prefix.size())}))
        return {false, "Could not duplicate variant animation"};
  }
  editor_.session_.document = std::move(candidate); editor_.evaluate(); editor_.push_history("Edit Layout Variants", before);
  return {true, copied_to};
}
} // namespace vecto::core
