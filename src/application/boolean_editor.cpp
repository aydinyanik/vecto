#include "vecto/core/base_paint.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/hierarchy_animation.hpp"
#include "creation_dispatch.hpp"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

std::string boolean_action_name(BooleanMode mode) {
  switch (mode) {
    case BooleanMode::union_: return "Unite Selection";
    case BooleanMode::difference: return "Subtract Selection";
    case BooleanMode::intersection: return "Intersect Selection";
    case BooleanMode::xor_: return "Exclude Selection";
    case BooleanMode::compound: return "Create Compound";
    case BooleanMode::punch: return "Create Punch";
  }
  return "Create Boolean";
}

bool branch_has_boolean_operand(const Document& document, const Uuid& id,
                                std::unordered_set<std::string>& visiting) {
  if (!visiting.insert(id.text()).second) return false;
  bool result = document.find_text(id) != nullptr;
  if (const auto* primitive = document.find_primitive(id))
    result = primitive->kind != PrimitiveKind::parametric_3d && !open_primitive(primitive->kind);
  else if (const auto* path = document.find_path(id))
    result = base_fill_entry(document, id) &&
        std::ranges::any_of(path->contours, [](const auto& contour) {
          return contour.closed && contour.anchors.size() >= 2;
        });
  else if (const auto* instance = document.find_instance(id))
    result = branch_has_boolean_operand(document, instance->source, visiting);
  else if (!result) {
    if (const auto* children = document.children_of(id))
      result = std::ranges::any_of(*children, [&](const Uuid& child) {
        return branch_has_boolean_operand(document, child, visiting);
      });
  }
  visiting.erase(id.text());
  return result;
}

}  // namespace

bool CreationCommands::boolean_operation_eligible() const {
  auto roots = editor_.session_.document.hierarchy_roots(editor_.session_.selection.ordered);
  std::erase_if(roots, [&](const auto& id) {
    const auto* image = editor_.session_.document.raster.find_image(id);
    return image && is_editorial_audio(*image);
  });
  if (roots.size() < 2) return false;
  const auto* board = editor_.session_.document.owning_artboard(roots.front());
  if (!board) return false;
  return std::ranges::all_of(roots, [&](const Uuid& root) {
    const auto* owner = editor_.session_.document.owning_artboard(root);
    std::unordered_set<std::string> visiting;
    return owner && owner->id == board->id &&
        !editor_.session_.document.effective_lock(root, LockScope::hierarchy) &&
        branch_has_boolean_operand(editor_.session_.document, root, visiting);
  });
}

ActionResult CreationCommands::create_boolean(CreationMode mode, BooleanMode boolean_mode) {
  if (!editor_.session_.document_open) return failure("cannot create in a closed document");
  if (editor_.session_.text_edit) return failure("cannot create Boolean while editing text");
  const bool streamed_preview = editor_.session_.transaction.has_value();
  if (streamed_preview &&
      (!(editor_.session_.document == editor_.session_.transaction->before.document) ||
       !(editor_.session_.selection == editor_.session_.transaction->before.selection))) {
    return failure("Boolean preview requires a fresh edit transaction");
  }
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  auto roots = candidate.hierarchy_roots(editor_.session_.selection.ordered);
  std::erase_if(roots, [&](const auto& id) {
    const auto* image = candidate.raster.find_image(id);
    return image && is_editorial_audio(*image);
  });
  mode = creation_dispatch::resolve_mode(mode, !roots.empty(), CreationMode::parent);
  const auto* active = candidate.find_artboard(editor_.session_.active_artboard_id);
  if (!active) return failure("the active artboard no longer exists");
  creation_dispatch::CreatedNodes created{
      creation_dispatch::primary_root(candidate, roots, editor_.session_.selection.primary)};

  if (mode == CreationMode::child) {
    for (const auto& root : roots) {
      if (candidate.find_instance(root) ||
          candidate.effective_lock(root, LockScope::hierarchy) ||
          candidate.children_of(root) == nullptr) {
        return failure("every selected node must be an unlocked hierarchy host");
      }
    }
  }
  const auto dispatched = creation_dispatch::dispatch(mode, roots, created,
      [&](Uuid& id) {
    id = candidate.create_boolean({active->id, std::nullopt, active->children.size()});
    return id.text().empty() ? failure("root Boolean creation target is invalid") : success();
  }, [&](const Uuid& root, Uuid& id) {
    const auto* board = candidate.owning_artboard(root);
    const auto* children = candidate.children_of(root);
    id = board && children ? candidate.create_boolean(
        {board->id, root, children->size()}, TransformIntent{}) : Uuid{};
    return id.text().empty() ? failure("child Boolean creation failed atomically") : success();
  }, [&](const Uuid& root, Uuid& id) {
    if (candidate.effective_lock(root, LockScope::hierarchy))
      return failure("hierarchy is locked");
    const auto* board = candidate.owning_artboard(root);
    const auto parent = candidate.parent_of(root);
    const auto* siblings = parent ? candidate.children_of(*parent)
                                  : board ? &board->children : nullptr;
    if (!board || !siblings) return failure("sibling Boolean target became unavailable");
    const auto found = std::ranges::find(*siblings, root);
    if (found == siblings->end()) return failure("sibling Boolean target became unavailable");
    const auto index = static_cast<std::size_t>(found - siblings->begin()) + 1;
    const auto* transform = candidate.transform_of(root);
    id = transform ? candidate.create_boolean({board->id, parent, index}, *transform) : Uuid{};
    return id.text().empty() ? failure("sibling Boolean creation failed atomically") : success();
  }, [&](Uuid& boolean) {
    const Uuid anchor = created.primary_root.value_or(roots.front());
    const auto* board = candidate.owning_artboard(anchor);
    if (!board) return failure("selection has no owning artboard");
    for (const auto& root : roots) {
      const auto* owner = candidate.owning_artboard(root);
      if (!owner || owner->id != board->id)
        return failure("a Boolean wrapper cannot span artboards");
      if (candidate.effective_lock(root, LockScope::hierarchy))
        return failure("hierarchy is locked");
    }
    const auto wrapper_parent = candidate.parent_of(anchor);
    const auto* siblings = wrapper_parent ? candidate.children_of(*wrapper_parent)
                                          : &board->children;
    const auto anchor_position = std::ranges::find(*siblings, anchor);
    if (anchor_position == siblings->end()) return failure("primary hierarchy position disappeared");
    const auto insertion = static_cast<std::size_t>(anchor_position - siblings->begin());
    const auto* anchor_transform = candidate.transform_of(anchor);
    if (!anchor_transform) return failure("primary transform disappeared");
    boolean = candidate.create_boolean(
        {board->id, wrapper_parent, insertion}, *anchor_transform);
    if (!boolean.text().empty() && streamed_preview &&
        candidate.hierarchy.hierarchy_animation_choices(roots, {board->id, boolean, 0}, true).affected)
      return failure("Click the Boolean action to choose animation handling; hover preview is unavailable");
    if (boolean.text().empty() ||
        !editor_.hierarchy.stage_hierarchy_move(candidate, roots, {board->id, boolean, 0}, true)) {
      return failure("Boolean wrapper creation failed atomically");
    }
    return success();
  });
  if (!dispatched.ok) return dispatched;

  for (const auto& id : created.ids) {
    auto value = *candidate.find_boolean(id);
    value.mode = boolean_mode;
    if (boolean_mode == BooleanMode::compound) value.name = "Compound";
    if (!candidate.replace_boolean(id, std::move(value)))
      return failure("Boolean operation mode could not be initialized");
  }

  editor_.session_.document = std::move(candidate);
  creation_dispatch::select_created(editor_.session_.selection, created);
  editor_.tools_.widget_mode = CanvasWidgetMode::parameter_widgets;
  editor_.evaluate();
  if (!streamed_preview)
    editor_.push_history(boolean_action_name(boolean_mode), before);
  return success();
}

}  // namespace vecto::core
