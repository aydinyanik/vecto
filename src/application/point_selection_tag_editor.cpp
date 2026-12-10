#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"

#include <algorithm>
#include <unordered_set>

namespace vecto::core {

const PointSelectionTag* PointTagCommands::active_point_selection_tag() const noexcept {
  if (!editor_.session_.selected_point_tag || editor_.session_.selection.primary != editor_.session_.selected_point_tag->owner)
    return nullptr;
  const auto* path = editor_.session_.document.find_path(editor_.session_.selected_point_tag->owner);
  if (!path) return nullptr;
  const auto found = std::ranges::find(path->point_selection_tags,
      editor_.session_.selected_point_tag->tag, &PointSelectionTag::id);
  return found == path->point_selection_tags.end() ? nullptr : &*found;
}

const std::optional<PointSelectionTagRef>&
PointTagCommands::selected_point_selection_tag() const noexcept { return editor_.session_.selected_point_tag; }

bool PointTagCommands::point_tag_editing() const noexcept {
  return editor_.session_.point_tag_editing && active_point_selection_tag();
}

ActionResult PointTagCommands::select_point_selection_tag(std::optional<PointSelectionTagRef> tag) {
  if (editor_.session_.transaction) return {false, "Finish the current edit before selecting a tag"};
  if (!tag) {
    editor_.session_.selected_point_tag.reset(); editor_.session_.point_tag_editing = false; editor_.session_.selected_constraint_tags.clear();
    return {true, {}};
  }
  const auto* path = editor_.session_.document.find_path(tag->owner);
  if (!path || std::ranges::find(path->point_selection_tags, tag->tag,
                                &PointSelectionTag::id) == path->point_selection_tags.end())
    return {false, "Point Selection Tag is unavailable"};
  if (editor_.session_.selection.primary != tag->owner || editor_.session_.selection.ordered.size() != 1)
    (void)editor_.session.set_selection(tag->owner);
  editor_.session_.selected_effect.reset();
  editor_.session_.selected_point_tag = std::move(tag);
  editor_.session_.point_tag_editing = false;
  return {true, {}};
}

ActionResult PointTagCommands::set_point_tag_editing(bool enabled) {
  if (enabled && (!active_point_selection_tag() || editor_.session_.transaction ||
      editor_.session_.document.effective_lock(editor_.session_.selected_point_tag->owner, LockScope::transform) ||
      editor_.session_.document.effective_lock(editor_.session_.selected_point_tag->owner, LockScope::selection)))
    return {false, "Select an unlocked Curve's Point Selection Tag first"};
  editor_.session_.point_tag_editing = enabled;
  return {true, {}};
}

ActionResult PointTagCommands::commit_point_selection_tags(std::vector<PointSelectionTag> tags,
                                                           std::string label) {
  if (!editor_.session_.document_open || editor_.session_.transaction || !editor_.session_.selection.primary)
    return {false, "Finish the current edit before changing a Point Selection Tag"};
  const auto* path = editor_.session_.document.find_path(*editor_.session_.selection.primary);
  if (!path) return {false, "Point Selection Tags support authored Curve anchors only"};
  if (path->point_selection_tags == tags) return {true, {}};
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.replace_point_selection_tags(path->id, std::move(tags)))
    return {false, "Point Selection Tag edit rejected: locked owner or invalid membership"};
  editor_.evaluate();
  editor_.push_history(std::move(label), before);
  return {true, {}};
}

ActionResult PointTagCommands::create_point_selection_tag(std::string name) {
  const auto* path = editor_.session_.selection.primary && editor_.session_.selection.ordered.size() == 1
      ? editor_.session_.document.find_path(*editor_.session_.selection.primary) : nullptr;
  if (!path) return {false, "Select one authored Curve; generated results and Point Clouds are unsupported"};
  PointSelectionTag tag{make_uuid_v7(), std::move(name), {}};
  for (const auto& selected : editor_.session_.path_components)
    if (selected.owner == path->id && selected.component == PathComponent::anchor)
      tag.members.push_back(selected.anchor);
  std::ranges::sort(tag.members, {}, &Uuid::text);
  tag.members.erase(std::unique(tag.members.begin(), tag.members.end()), tag.members.end());
  auto tags = path->point_selection_tags;
  tags.push_back(tag);
  const PointSelectionTagRef ref{path->id, tag.id};
  const auto result = commit_point_selection_tags(std::move(tags), "Create Point Selection Tag");
  if (result.ok) (void)select_point_selection_tag(ref);
  return result;
}

ActionResult PointTagCommands::rename_point_selection_tag(std::string name) {
  const auto* active = active_point_selection_tag();
  if (!active) return {false, "Select a Point Selection Tag"};
  if (name.empty() || name.size() > 256 || name.find_first_not_of(" \t\r\n") == std::string::npos)
    return {false, "Tag name must contain 1–256 bytes of text"};
  auto tags = editor_.session_.document.find_path(editor_.session_.selected_point_tag->owner)->point_selection_tags;
  std::ranges::find(tags, active->id, &PointSelectionTag::id)->name = std::move(name);
  return commit_point_selection_tags(std::move(tags), "Rename Point Selection Tag");
}

ActionResult PointTagCommands::delete_point_selection_tag() {
  const auto* active = active_point_selection_tag();
  if (!active) return {false, "Select a Point Selection Tag"};
  auto tags = editor_.session_.document.find_path(editor_.session_.selected_point_tag->owner)->point_selection_tags;
  const Uuid id = active->id;
  std::erase_if(tags, [&](const auto& tag) { return tag.id == id; });
  const auto result = commit_point_selection_tags(std::move(tags), "Delete Point Selection Tag");
  if (result.ok) editor_.session_.point_tag_editing = false;
  return result;
}

ActionResult PointTagCommands::edit_point_tag_members(PointMembershipAction action,
                                                      std::span<const Uuid> anchors) {
  const auto* active = active_point_selection_tag();
  if (!active) return {false, "Select a Point Selection Tag"};
  const auto* path = editor_.session_.document.find_path(editor_.session_.selected_point_tag->owner);
  std::unordered_set<std::string> valid;
  for (const auto& contour : path->contours)
    for (const auto& anchor : contour.anchors) valid.insert(anchor.id.text());
  for (const auto& anchor : anchors)
    if (!valid.contains(anchor.text())) return {false, "Membership must reference this Curve's anchors"};
  std::unordered_set<std::string> members;
  if (action != PointMembershipAction::replace && action != PointMembershipAction::clear)
    for (const auto& member : active->members) members.insert(member.text());
  if (action == PointMembershipAction::invert) {
    for (const auto& id : valid) {
      if (!members.erase(id)) members.insert(id);
    }
  } else if (action != PointMembershipAction::clear) {
    std::unordered_set<std::string> visited;
    for (const auto& anchor : anchors) {
      if (!visited.insert(anchor.text()).second) continue;
      if (action == PointMembershipAction::subtract) members.erase(anchor.text());
      else if (action == PointMembershipAction::toggle) {
        if (!members.erase(anchor.text())) members.insert(anchor.text());
      } else members.insert(anchor.text());
    }
  }
  auto tags = path->point_selection_tags;
  auto& destination = *std::ranges::find(tags, active->id, &PointSelectionTag::id);
  destination.members.clear();
  for (const auto& id : members) destination.members.push_back(Uuid{id});
  std::ranges::sort(destination.members, {}, &Uuid::text);
  return commit_point_selection_tags(std::move(tags), "Edit Point Selection Tag Membership");
}

ActionResult PointTagCommands::store_point_selection_in_tag() {
  std::vector<Uuid> anchors;
  if (!active_point_selection_tag()) return {false, "Select a Point Selection Tag"};
  for (const auto& selected : editor_.session_.path_components)
    if (selected.owner == editor_.session_.selected_point_tag->owner && selected.component == PathComponent::anchor)
      anchors.push_back(selected.anchor);
  return edit_point_tag_members(PointMembershipAction::replace, anchors);
}

ActionResult PointTagCommands::restore_point_selection_from_tag() {
  const auto* tag = active_point_selection_tag();
  if (!tag) return {false, "Select a Point Selection Tag"};
  editor_.session_.point_tag_editing = false;
  editor_.session_.path_components.clear(); editor_.session_.primary_path_component.reset();
  const auto* path = editor_.session_.document.find_path(editor_.session_.selected_point_tag->owner);
  for (const auto& contour : path->contours)
    for (const auto& anchor : contour.anchors)
      if (tag->contains(anchor.id)) editor_.session_.path_components.push_back(
          {path->id, contour.id, anchor.id, PathComponent::anchor});
  if (!editor_.session_.path_components.empty()) editor_.session_.primary_path_component = editor_.session_.path_components.back();
  return {true, {}};
}

} // namespace vecto::core
