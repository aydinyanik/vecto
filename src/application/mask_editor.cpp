#include "vecto/core/mask_commands.hpp"
#include "vecto/core/cryptomatte.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/object_capabilities.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/pixel_selection_refine_edge.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) { return {false, std::move(message)}; }

// A placed Mask's anchor is its world transform, so Follow parent starts aligned.
bool anchor_at_world(Document& document, const Uuid& id) {
  const auto* mask = document.masks.find(id);
  const auto world = document.world_matrix(id);
  if (!mask || !world) return false;
  auto edited = *mask;
  edited.anchor = *world;
  return document.masks.replace(std::move(edited));
}

}  // namespace

ActionResult MaskCommands::set_source(std::optional<Uuid> source, std::optional<FxBranchSource> branch, bool preview,
                                      std::optional<bool> invert, std::optional<std::vector<std::string>> cryptomatte) {
  std::vector<PropertyEdit> edits{{std::string(kMaskObjectSource), source ? source->text() : std::string{}}};
  if (invert) edits.push_back({std::string(kMaskObjectInvert), *invert});
  if (cryptomatte) {
    edits.push_back({std::string(kMaskObjectInterpretation), std::string(mask_enum_name(MaskInterpretation::cryptomatte))});
    edits.push_back({std::string(kMaskObjectMattes), cryptomatte_matte_text(*cryptomatte)});
  }
  // A Cryptomatte layer is data, not artwork: assigning it hides it, in the same step.
  const bool hide_layer = cryptomatte && source && !preview;
  if (!branch && !preview && !hide_layer) return editor_.properties.set_properties(edits, "Set Mask Source");
  const auto started = editor_.session.begin_transaction("Set Mask Source");
  if (!started.ok) return started;
  if (branch && (!source || branch->id != *source || !editor_.session_.document.register_fx_branch_source(*branch))) {
    editor_.session.cancel_transaction();
    return failure("The FX branch is no longer available.");
  }
  const auto result = editor_.properties.stream_properties(edits);
  if (!result.ok || !editor_.session_.document.finite()) {
    editor_.session.cancel_transaction();
    return failure("This source would create a cyclic dependency, or is unavailable. The Mask is unchanged.");
  }
  const auto* layer = hide_layer ? editor_.session_.document.object_of(*source) : nullptr;
  if (layer && layer->visibility != Visibility::off &&
      !editor_.session_.document.set_visibility({*source}, Visibility::off)) {
    editor_.session.cancel_transaction();
    return failure("The Cryptomatte layer could not be hidden. The Mask is unchanged.");
  }
  return preview ? ActionResult{true, {}} : editor_.session.commit_transaction();
}

ActionResult MaskCommands::create_from_selection() {
  if (editor_.session_.transaction || editor_.session_.text_edit)
    return failure("finish the active edit before creating a Mask");
  // An active pixel selection on the selected Paint Layer masks that layer, as
  // a selection does when a layer mask is added: the selection becomes a Paint
  // Field and a Mask of the layer sourced from it.
  if (const auto target = editor_.paint_layers.pixel_selection_target()) {
    const auto* selection = editor_.paint_layers.pixel_selection_for(*target);
    const auto* layer = editor_.session_.document.raster.find_paint_layer(*target);
    if (selection && layer) {
      try {
        return editor_.paint_layers.add_selection_field(*target, pixel_mask_paint_field(*selection, layer->density), true);
      } catch (const std::exception& error) {
        return failure(error.what());
      }
    }
  }
  Document candidate = editor_.session_.document;
  std::vector<Uuid> created;
  for (const auto& source : editor_.session_.selection.ordered) {
    if (const auto* image = candidate.raster.find_image(source); image && is_editorial_audio(*image)) continue;
    if (!valid_procedural_reference(candidate, Uuid{}, ProceduralReferenceRule::mask_source,
                                    AnimationValue{source.text()})) continue;
    const auto* board = candidate.owning_artboard(source);
    const auto parent = candidate.parent_of(source);
    const auto* siblings = parent ? candidate.children_of(*parent) : board ? &board->children : nullptr;
    if (!board || !siblings) continue;
    const auto at = std::ranges::find(*siblings, source);
    if (at == siblings->end()) continue;
    MaskObjectIntent mask;
    mask.name = std::string(candidate.name_of(source)) + " Mask";
    mask.source = source;
    const auto id = candidate.masks.create(
        HierarchyTarget{board->id, parent, std::size_t(at - siblings->begin()) + 1}, std::move(mask));
    if (id.empty() || !anchor_at_world(candidate, id)) return failure("A Mask cannot be added to a locked or Instance parent");
    created.push_back(id);
  }
  if (created.empty()) return failure("Select the objects to create Masks from");
  // A Mask's source usually serves only as the Mask; Show Source brings it back.
  std::vector<Uuid> sources;
  for (const auto& id : created) sources.push_back(*candidate.masks.find(id)->source);
  (void)candidate.set_visibility(sources, Visibility::off);
  if (!candidate.finite()) return failure("Mask creation was rejected without mutation");
  const auto result = editor_.structural_action(created.size() == 1 ? "Create Mask from Object" : "Create Masks from Objects", [&] {
    editor_.session_.document = std::move(candidate);
    editor_.session_.selection.ordered = created;
    editor_.session_.selection.primary = created.back();
    return true;
  });
  return result;
}

bool MaskCommands::can_add(const Uuid& owner, std::optional<Uuid> component) const {
  const auto& document = editor_.session_.document;
  const auto capabilities = object_capabilities(document, owner);
  const auto* board = document.owning_artboard(owner);
  if ((!capabilities.geometry_output && !capabilities.image_effects) || !board ||
      document.masks.find(owner) || document.find_instance(owner) || !document.children_of(owner) ||
      board->locks.contains(LockScope::hierarchy) || document.effective_lock(owner, LockScope::hierarchy, true)) return false;
  if (!component) return true;
  const auto* appearance = document.appearance.appearance_of(owner);
  if (!appearance) return false;
  if (std::ranges::find(appearance->base_entries, *component, &AppearanceEntry::id) != appearance->base_entries.end()) return true;
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
    if (!definition) continue;
    if (std::ranges::find(definition->entries, *component, &AppearanceEntry::id) != definition->entries.end()) return true;
    const auto effect = std::ranges::find(definition->effects, *component, &EffectEntry::id);
    if (effect != definition->effects.end()) return effect->type != EffectType::mask;
  }
  return false;
}

ActionResult MaskCommands::add_to_selection(bool focused_effect) {
  const auto effect = focused_effect ? editor_.session.selected_effect() : std::nullopt;
  std::vector<Uuid> owners;
  for (const auto& owner : editor_.session_.selection.ordered)
    if (can_add(owner, effect ? std::optional{effect->effect} : std::nullopt)) owners.push_back(owner);
  return add(owners, effect ? std::optional{effect->effect} : std::nullopt);
}

ActionResult MaskCommands::add(const std::vector<Uuid>& owners, std::optional<Uuid> component) {
  if (editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before adding a Mask");
  if (owners.empty()) return failure("Select an unlocked object or FX that can receive a Mask");
  Document candidate = editor_.session_.document;
  std::vector<Uuid> created;
  std::vector<Uuid> visited;
  for (const auto& owner : owners) {
    if (std::ranges::find(visited, owner) != visited.end()) continue;
    visited.push_back(owner);
    if (!can_add(owner, component)) return failure("This object or component cannot receive a Mask");
    MaskObjectIntent mask;
    mask.component = component;
    const auto* board = candidate.owning_artboard(owner);
    const auto id = candidate.masks.create({board->id, owner, candidate.children_of(owner)->size()}, std::move(mask));
    if (id.empty() || !anchor_at_world(candidate, id)) return failure("The Mask could not be attached");
    created.push_back(id);
  }
  if (!candidate.finite()) return failure("Mask creation was rejected without mutation");
  return editor_.structural_action(created.size() == 1 ? "Add Mask" : "Add Masks", [&] {
    editor_.session_.document = std::move(candidate);
    editor_.session_.selection.ordered = created;
    editor_.session_.selection.primary = created.back();
    editor_.session_.selected_effect.reset();
    return true;
  });
}

ActionResult MaskCommands::place(const std::vector<Uuid>& masks, const HierarchyTarget& target,
                                 std::optional<Uuid> component, MaskPlacementMode mode, bool keep_selection) {
  if (editor_.session_.transaction || editor_.session_.text_edit)
    return failure("finish the active edit before placing a Mask");
  if (masks.empty() || std::ranges::any_of(masks, [&](const Uuid& id) { return !editor_.session_.document.masks.find(id); }))
    return failure("Only Masks can be placed on an FX");
  Document candidate = editor_.session_.document;
  std::vector<Uuid> placed = masks;
  if (mode == MaskPlacementMode::move) {
    if (!editor_.hierarchy.stage_hierarchy_move(candidate, masks, target)) return failure("Mask move was rejected without mutation");
  } else {
    std::string error;
    placed = candidate.hierarchy.duplicate_hierarchy(masks, target, &error);
    if (placed.size() != masks.size()) return failure(error.empty() ? "Mask copy was rejected without mutation" : error);
    if (mode == MaskPlacementMode::link)
      for (std::size_t i = 0; i < placed.size(); ++i) {
        auto copy = *candidate.masks.find(placed[i]);
        // A link shares its master's Mask FX instead of carrying a copy.
        if (const auto* appearance = candidate.appearance.appearance_of(copy.id))
          for (const auto tag : std::vector<Uuid>(appearance->style_tags))
            if (!candidate.appearance.delete_style_tag(tag)) return failure("Mask link was rejected without mutation");
        std::erase_if(candidate.mutable_animation_tracks(), [&](const AnimationTrack& track) {
          return track.owner == copy.id && mask_shared_property(track.property);
        });
        copy.link = mask_settings_owner(candidate, *candidate.masks.find(masks[i])).id;
        if (copy.link == std::optional{copy.id}) copy.link.reset();
        if (!candidate.masks.replace(std::move(copy))) return failure("Mask link was rejected without mutation");
      }
  }
  for (const auto& id : placed) {
    auto mask = *candidate.masks.find(id);
    mask.component = component;
    if (!candidate.masks.replace(std::move(mask))) return failure("Mask placement was rejected without mutation");
  }
  if (!candidate.finite()) return failure("The Mask would depend on its own result");
  const char* label = mode == MaskPlacementMode::move ? "Move Mask" : mode == MaskPlacementMode::copy ? "Copy Mask" : "Link Mask";
  const auto result = editor_.structural_action(label, [&] {
    editor_.session_.document = std::move(candidate);
    if (!keep_selection) {
      editor_.session_.selection.ordered = placed;
      editor_.session_.selection.primary = placed.back();
    }
    return true;
  });
  return result;
}

namespace {
std::vector<Uuid> mask_sources(const Document& document, const std::vector<Uuid>& masks) {
  std::vector<Uuid> sources;
  for (const auto& id : masks)
    if (const auto* mask = document.masks.find(id))
      if (const auto source = mask_settings_owner(document, *mask).source;
          source && !document.find_fx_branch_source(*source) && std::ranges::find(sources, *source) == sources.end()) sources.push_back(*source);
  return sources;
}
}  // namespace

ActionResult MaskCommands::set_source_visible(const std::vector<Uuid>& masks, bool visible) {
  const auto sources = mask_sources(editor_.session_.document, masks);
  if (sources.empty()) return failure("Choose a source for the Mask first");
  return editor_.structural_action(visible ? "Show Mask Source" : "Hide Mask Source", [&] {
    return editor_.session_.document.set_visibility(sources, visible ? Visibility::inherit : Visibility::off);
  });
}

std::optional<bool> MaskCommands::source_visible(const std::vector<Uuid>& masks) const {
  const auto& document = editor_.session_.document;
  std::optional<bool> shown;
  for (const auto& source : mask_sources(document, masks)) {
    const bool visible = document.visibility_of(source) != Visibility::off;
    if (shown && *shown != visible) return std::nullopt;
    shown = visible;
  }
  return shown;
}

bool MaskCommands::update_selection_preview() {
  const auto& document = editor_.session_.document;
  const auto& selected = editor_.session_.selection.ordered;
  const bool masks_only = !selected.empty() &&
      std::ranges::all_of(selected, [&](const Uuid& id) { return document.masks.find(id); });
  // Selecting Masks opens Mask mode; Transform, once chosen, holds while they stay selected.
  if (masks_only && selected != mask_selection_) mask_mode_ = true;
  mask_selection_ = masks_only ? selected : std::vector<Uuid>{};
  std::vector<Uuid> masks;
  if (mask_mode_ && masks_only) masks = selected;
  // Cryptomatte Masks are picked on their ID colors: Mask mode switches to ID Colors when
  // the selection becomes Cryptomatte Masks only, and back to Heat Map when it does not.
  const bool cryptomatte = !masks.empty() && std::ranges::all_of(masks, [&](const Uuid& id) {
    return effective_mask_settings(document, *document.masks.find(id)).interpretation == MaskInterpretation::cryptomatte;
  });
  if (!masks.empty() && cryptomatte != previewed_cryptomatte_) {
    if (cryptomatte && display_ == MaskDisplay::heat_map) display_ = MaskDisplay::id_colors;
    if (!cryptomatte && display_ == MaskDisplay::id_colors) display_ = MaskDisplay::heat_map;
    previewed_cryptomatte_ = cryptomatte;
  }
  const auto display = masks.empty() ? MaskDisplay::none : display_;
  // A pick preview belongs to the Mask mode it was made in.
  if (masks != previewing_) (void)set_matte_preview({});
  if (masks == previewing_ && display == previewed_display_ && combined_ == previewed_combined_) return false;
  std::vector<Uuid> owners;
  // A root Mask has no parent: the Mask itself re-evaluates its scope.
  for (const auto* ids : {&previewing_, &masks})
    for (const auto& id : *ids) {
      owners.push_back(id);
      if (const auto parent = document.parent_of(id)) owners.push_back(*parent);
    }
  previewing_ = masks;
  previewed_display_ = display;
  previewed_combined_ = combined_;
  auto& evaluator = editor_.evaluation_.evaluator();
  evaluator.set_mask_display(std::move(masks), display, combined_);
  evaluator.invalidate_owners(owners);
  return true;
}

void MaskCommands::set_mask_mode(bool enabled) {
  mask_mode_ = enabled;
  sync_selection_preview();
}

void MaskCommands::set_combined(bool combined) {
  combined_ = combined;
  sync_selection_preview();
}

void MaskCommands::set_display(MaskDisplay display) {
  if (display == MaskDisplay::none) return;
  display_ = display;
  sync_selection_preview();
}

void MaskCommands::sync_selection_preview() {
  if (update_selection_preview()) editor_.evaluate();
}

ActionResult MaskCommands::make_unique(const std::vector<Uuid>& masks) {
  Document candidate = editor_.session_.document;
  bool changed = false;
  for (const auto& id : masks) {
    const auto* mask = candidate.masks.find(id);
    const auto* master = mask && mask->link ? candidate.masks.find(*mask->link) : nullptr;
    if (!master) continue;
    const auto shared = *master;
    auto unique = *mask;
    unique.link.reset();
    unique.source = shared.source;
    unique.mask.interpretation = shared.mask.interpretation;
    unique.mattes = shared.mattes;
    unique.mask.stage = shared.mask.stage;
    unique.mask.invert = shared.mask.invert;
    unique.mask.feather = shared.mask.feather;
    if (!candidate.masks.replace(std::move(unique)) ||
        !candidate.masks.copy_shared_animation_and_fx(shared.id, id))
      return failure("Make Unique was rejected without mutation");
    changed = true;
  }
  if (!changed) return failure("Select linked Masks to make unique");
  if (!candidate.finite()) return failure("Make Unique was rejected without mutation");
  return editor_.structural_action("Make Mask Unique", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

}  // namespace vecto::core
