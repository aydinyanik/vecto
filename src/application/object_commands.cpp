#include "vecto/core/editor_core.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/material_object.hpp"
#include "layer_3d_authoring.hpp"
#include "document/layer_3d_document.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) {
  return {false, std::move(message)};
}

bool contains(const std::vector<Uuid>& values, const Uuid& value) noexcept {
  return std::ranges::find(values, value) != values.end();
}

std::optional<HierarchyTarget>
insertion_after_selection(const Document& document,
                          const SelectionState& selection,
                          const Uuid& active_artboard) {
  const auto* fallback_board = document.find_artboard(active_artboard);
  if (!fallback_board) return std::nullopt;
  const auto roots = document.hierarchy_roots(selection.ordered);
  if (roots.empty()) {
    return HierarchyTarget{active_artboard, std::nullopt,
                           fallback_board->children.size()};
  }

  Uuid anchor = roots.back();
  if (selection.primary) {
    Uuid cursor = *selection.primary;
    while (true) {
      if (contains(roots, cursor)) {
        anchor = cursor;
        break;
      }
      const auto parent = document.parent_of(cursor);
      if (!parent) break;
      cursor = *parent;
    }
  }
  const auto* board = document.owning_artboard(anchor);
  if (!board) return std::nullopt;
  const auto parent = document.parent_of(anchor);
  const auto* siblings = parent ? document.children_of(*parent) : &board->children;
  if (!siblings) return std::nullopt;
  const auto found = std::ranges::find(*siblings, anchor);
  if (found == siblings->end()) return std::nullopt;
  return HierarchyTarget{
      board->id, parent,
      static_cast<std::size_t>(found - siblings->begin()) + 1};
}

}  // namespace

ActionResult HierarchyCommands::rename_object(const Uuid& id, std::string name) {
  if (!editor_.session_.document.object_of(id)) return failure("object does not exist");
  std::string error;
  const auto result = editor_.structural_action("Rename Object", [&] {
    return editor_.session_.document.rename_node(id, std::move(name), &error);
  });
  return error.empty() ? result : ActionResult{false, std::move(error)};
}

ActionResult HierarchyCommands::duplicate_selection() {
  if (editor_.session_.selection.ordered.empty())
    return failure("select one or more objects to duplicate");
  return duplicate_objects(editor_.session_.selection.ordered, editor_.session_.selection.primary);
}

ActionResult HierarchyCommands::duplicate_objects(const std::vector<Uuid>& ids, std::optional<Uuid> primary) {
  if (ids.empty()) return failure("select one or more objects to duplicate");
  SelectionState anchor;
  anchor.ordered = ids;
  anchor.primary = std::move(primary);
  const auto target = insertion_after_selection(editor_.session_.document, anchor, editor_.session.active_artboard_id());
  if (!target) return failure("duplicate destination is unavailable");
  return duplicate_hierarchy(ids, *target, "Duplicate Objects", true);
}

ActionResult CreationCommands::create_instance() {
  return create_instances(editor_.session_.selection.ordered, editor_.session_.selection.primary);
}

ActionResult CreationCommands::create_instances(const std::vector<Uuid>& ids, std::optional<Uuid> primary) {
  if (ids.empty())
    return failure("select an object to use as the Instance reference");
  SelectionState anchor;
  anchor.ordered = ids;
  anchor.primary = std::move(primary);
  const auto target = insertion_after_selection(editor_.session_.document, anchor, editor_.session.active_artboard_id());
  if (!target) return failure("Instance destination is unavailable");
  return editor_.hierarchy.create_linked_instances(editor_.session_.document.hierarchy_roots(ids), *target);
}

ActionResult HierarchyCommands::begin_drag_copy(bool linked) {
  if (editor_.session_.transaction)
    return failure("finish the active edit before starting a drag copy");
  if (editor_.session_.selection.ordered.empty())
    return failure("select one or more objects to drag");
  const auto target = insertion_after_selection(
      editor_.session_.document, editor_.session_.selection, editor_.session.active_artboard_id());
  if (!target) return failure("drag-copy destination is unavailable");

  const auto history_before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  const auto roots = candidate.hierarchy_roots(editor_.session_.selection.ordered);
  std::string error;
  const auto created = linked
      ? candidate.hierarchy.create_linked_instances(roots, *target, &error)
      : candidate.hierarchy.duplicate_hierarchy(roots, *target, &error);
  if (!linked) editor_.drawing_layers.duplicate_rig_partners(candidate, roots, created);
  if (created.empty())
    return failure(!error.empty() ? std::move(error) : linked ? "instance drag was rejected without mutation"
                                                            : "copy drag was rejected without mutation");
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, created,
      Layer3DNormalizationPolicy::preserve_destination_slots, roots);
  if (const auto result = Layer3DAuthoring(*this).apply(candidate, normalization); !result.ok) return result;
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = created;
  editor_.session_.selection.primary = created.back();
  editor_.session_.selection.range_anchor = editor_.session_.selection.primary;
  const auto baseline = editor_.snapshot();
  editor_.session_.transaction = Transaction{
      linked ? "Instance Drag" : "Copy Drag", baseline, created,
      history_before};
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  editor_.evaluation_.include_canvas_isolation_roots(created);
  editor_.evaluate();
  return {true, {}};
}

ActionResult HierarchyCommands::set_instance_reference(
    const std::vector<Uuid>& instances, const Uuid& source) {
  editor_.motion.end_motion_audition();
  const auto result = editor_.structural_action("Set Instance Reference", [&] {
    if (instances.empty()) return false;
    Document candidate = editor_.session_.document;
    for (const auto& id : instances) {
      const AnimationPropertyAddress address{id, std::string(kInstanceSource)};
      if (!animation_component_editable(candidate, address)) return false;
      const auto* track = candidate.find_base_animation_track(id, kInstanceSource);
      if ((track && track->enabled) || (!track && editor_.timeline_.auto_key)) {
        if (!candidate.upsert_animation_key(id, address.property, editor_.timeline_.current_frame, source.text(),
                                            AnimationInterpolation::step)) return false;
      } else if (!candidate.set_instance_sources({id}, source)) return false;
    }
    if (!candidate.finite()) return false;
    const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, instances);
    if (!Layer3DAuthoring(*this).apply(candidate, normalization).ok) return false;
    publish_component_edit(editor_.session_.document, std::move(candidate), instances);
    return true;
  });
  if (!result.ok && result.message == "operation made no change")
    return failure("Instance reference edit rejected: missing or locked target, or a cycle in base/keyed references");
  return result;
}

ActionResult HierarchyCommands::make_instance_master(const Uuid& instance) {
  if (editor_.session_.transaction)
    return failure("finish the active edit before making an Instance master");
  if (editor_.session_.document.find_base_animation_track(instance, kInstanceSource))
    return failure("Make Master requires a fixed source: retained instance.source keys cannot be represented by a concrete master; remove that track first");
  if (const auto* found = editor_.session_.document.find_instance(instance); found && !found->overrides.empty())
    return failure("Reset the Instance's overrides before making it the master");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::string error;
  const auto master = candidate.make_instance_master(instance, &error);
  if (!master)
    return failure(error.empty() ? "Instance cannot become master because its hierarchy, locks, or references are incompatible"
                                 : std::move(error));
  const std::array roots{*master, editor_.session_.document.find_instance(instance)->source};
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, roots);
  if (const auto result = Layer3DAuthoring(*this).apply(candidate, normalization); !result.ok) return result;
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = {*master};
  editor_.session_.selection.primary = *master;
  editor_.session_.selection.range_anchor = *master;
  editor_.evaluate();
  editor_.push_history("Make Instance Master", before);
  return {true, {}};
}

ActionResult HierarchyCommands::paste_hierarchy(const std::vector<Uuid>& source_ids) {
  if (source_ids.empty() ||
      std::ranges::any_of(source_ids, [this](const Uuid& id) {
        return !editor_.session_.document.contains_node(id);
      })) {
    return failure("copied objects are no longer available");
  }
  auto destination_selection=editor_.session_.selection;
  // Activating another artboard can leave the copied source selected. It must
  // not redirect Paste back into that source artboard.
  std::erase_if(destination_selection.ordered,[&](const Uuid& id) {
    const auto* board=editor_.session_.document.owning_artboard(id);
    return !board || board->id!=editor_.session.active_artboard_id();
  });
  if(destination_selection.primary && std::ranges::find(destination_selection.ordered,*destination_selection.primary)==destination_selection.ordered.end())
    destination_selection.primary.reset();
  auto target = insertion_after_selection(editor_.session_.document, destination_selection, editor_.session.active_artboard_id());
  if (!target) return failure("paste destination is unavailable");
  target->preserve_artboard_coordinates=true;
  return duplicate_hierarchy(source_ids, *target, "Paste Objects", true);
}

ActionResult HierarchyCommands::paste_hierarchy(const Document& source, const std::vector<Uuid>& source_ids) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before pasting objects");
  auto selection = editor_.session_.selection;
  std::erase_if(selection.ordered, [&](const Uuid& id) {
    const auto* board = editor_.session_.document.owning_artboard(id);
    return !board || board->id != editor_.session.active_artboard_id();
  });
  if (selection.primary && !contains(selection.ordered, *selection.primary)) selection.primary.reset();
  auto target = insertion_after_selection(editor_.session_.document, selection, editor_.session.active_artboard_id());
  if (!target) return failure("Paste destination is unavailable");
  target->preserve_artboard_coordinates = true;
  auto candidate = editor_.session_.document;
  std::string error;
  const auto created = candidate.import_hierarchy(source, source_ids, *target, error);
  if (created.empty()) return failure(std::move(error));
  if (auto refusal = material_placement_refusal(editor_.session_.document, candidate); !refusal.empty())
    return failure(std::move(refusal));
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, created);
  if (const auto result = Layer3DAuthoring(*this).apply(candidate, normalization); !result.ok) return result;
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = created;
  editor_.session_.selection.primary = created.back();
  editor_.session_.selection.range_anchor = created.back();
  editor_.evaluation_.include_canvas_isolation_roots(created);
  editor_.evaluate();
  editor_.push_history("Paste Objects", before);
  return {true, {}};
}

}  // namespace vecto::core
