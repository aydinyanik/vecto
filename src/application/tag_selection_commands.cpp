#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/surface_material.hpp"
#include <algorithm>
namespace vecto::core {
std::optional<Uuid> ConstraintCommands::tag_owner(const Uuid& tag) const {
  const auto& document = editor_.session_.document;
  if (const auto* material = document.surface_materials.find_tag(tag)) return material->owner;
  return document.object_constraints.owner_of_tag(tag);
}
AnimationPropertyAddress ConstraintCommands::enabled_address(const Uuid& tag) const {
  if (const auto* material = editor_.session_.document.surface_materials.find_tag(tag))
    return {material->owner, "surface_material_tag." + tag.text() + ".enabled"};
  return {tag_owner(tag).value_or(Uuid{}), constraint_tag_address(tag, kConstraintEnabled)};
}
ActionResult ConstraintCommands::remove_tags(const std::vector<Uuid>& tags) {
  auto candidate = editor_.session_.document;
  std::size_t removed{};
  for (const auto& tag : tags) {
    const auto owner = tag_owner(tag);
    if (!owner) continue;
    if (candidate.effective_lock(*owner, LockScope::full_branch)) return {false, "The tag's object is locked"};
    if (candidate.surface_materials.find_tag(tag)) {
      if (!candidate.surface_materials.remove_tag(tag)) return {false, "Material tag no longer exists"};
      ++removed;
      continue;
    }
    auto remaining = candidate.object_constraints.find(*owner)->tags;
    std::erase_if(remaining, [&](const auto& value) { return value.id == tag; });
    if (!candidate.object_constraints.set(*owner, std::move(remaining))) return {false, "The constraint's object is locked"};
    ++removed;
  }
  if (!removed) return {false, "Tag no longer exists"};
  const bool materials = std::ranges::any_of(tags, [&](const auto& id) {
    return editor_.session_.document.surface_materials.find_tag(id) != nullptr;
  });
  const auto result = editor_.structural_action(materials ? (removed == 1 ? "Delete Tag" : "Delete Tags")
      : (removed == 1 ? "Delete Constraint" : "Delete Constraints"),
      [&] { editor_.session_.document = std::move(candidate); return true; });
  if (result.ok) std::erase_if(editor_.session_.selected_constraint_tags, [&](const Uuid& id) {
    return std::ranges::find(tags, id) != tags.end();
  });
  return result;
}

ActionResult ConstraintCommands::rename_tag(const Uuid& tag, std::string name) {
  const auto owner = tag_owner(tag);
  if (!owner) return {false, "Tag no longer exists"};
  if (editor_.session_.document.surface_materials.find_tag(tag))
    return editor_.structural_action("Rename Material Tag", [&] {
      return editor_.session_.document.surface_materials.rename_tag(tag, std::move(name));
    });
  auto tags = editor_.session_.document.object_constraints.find(*owner)->tags;
  std::ranges::find(tags, tag, &ConstraintTag::id)->name = std::move(name);
  return editor_.structural_action("Rename Constraint",
      [&] { return editor_.session_.document.object_constraints.set(*owner, std::move(tags)); });
}

ActionResult ConstraintCommands::select_tags(std::vector<Uuid> tags) {
  if (editor_.session_.transaction) return {false, "Finish the current edit before selecting a tag"};
  std::vector<Uuid> owners;
  for (const auto& tag : tags) {
    const auto owner = tag_owner(tag);
    if (!owner) return {false, "Tag no longer exists"};
    if (std::ranges::find(owners, *owner) == owners.end()) owners.push_back(*owner);
  }
  if (!tags.empty() && std::ranges::any_of(owners, [&](const Uuid& owner) {
        return std::ranges::find(editor_.session_.selection.ordered, owner) == editor_.session_.selection.ordered.end();
      }))
    (void)editor_.session.set_selection(owners, owners.front());
  editor_.session_.selected_effect.reset();
  editor_.session_.selected_point_tag.reset();
  editor_.session_.point_tag_editing = false;
  editor_.session_.selected_constraint_tags = std::move(tags);
  return {true, {}};
}

std::vector<Uuid> ConstraintCommands::selected_tags() const {
  const auto& selected = editor_.session_.selection.ordered;
  std::vector<Uuid> result;
  for (const auto& tag : editor_.session_.selected_constraint_tags)
    if (const auto owner = tag_owner(tag);
        owner && std::ranges::find(selected, *owner) != selected.end())
      result.push_back(tag);
  return result;
}

}
