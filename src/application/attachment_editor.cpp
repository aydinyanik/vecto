#include "vecto/core/editor_core.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/attachment.hpp"
namespace vecto::core {
ActionResult PhysicsCommands::assign_attachment_role(std::optional<Uuid> role,std::string new_name) {
  Document candidate=editor_.session_.document;std::vector<Uuid> eligible;
  for(const auto& id:editor_.session_.selection.ordered)if(const auto* group=candidate.find_group(id);
      group&&group->children.empty()&&!candidate.effective_lock(id,LockScope::transform))eligible.push_back(id);
  if(eligible.empty())return {false,"Select empty Nulls to assign an attachment role"};
  if(!new_name.empty()){role=candidate.attachments.create_attachment_role(std::move(new_name));if(role->text().empty())return {false,"Enter a role name"};}
  for(const auto& id:eligible) {
    if(!role){if(candidate.attachments.attachment_tag(id)&&!candidate.attachments.remove_attachment_tag(id))return {false,"Cannot remove attachment"};continue;}
    AttachmentTag tag;if(const auto* old=candidate.attachments.attachment_tag(id))tag=*old;
    tag.owner=id;tag.role=*role;if(!candidate.attachments.set_attachment_tag(tag))return {false,"Cannot assign this attachment role"};
  }
  return editor_.structural_action("Assign Attachment Role",[&]{editor_.session_.document=std::move(candidate);return true;});
}
ActionResult PhysicsCommands::set_attachment_placement(std::optional<Point> bounds) {
  Document candidate=editor_.session_.document;std::size_t count{};
  for(const auto& id:editor_.session_.selection.ordered)if(const auto* tag=candidate.attachments.attachment_tag(id);
      tag&&!candidate.effective_lock(id,LockScope::transform)) {
    auto copy=*tag;copy.parent_bounds=bounds;
    if(!candidate.attachments.set_attachment_tag(copy))return {false,"Bounds placement needs a parent object"};
    ++count;
  }
  if(!count)return {false,"Select attachment nulls"};
  return editor_.structural_action("Place Attachments",[&]{editor_.session_.document=std::move(candidate);return true;});
}
ActionResult PhysicsCommands::create_attachment_nulls(const Uuid& role,std::optional<Point> bounds) {
  Document candidate=editor_.session_.document;const auto* r=candidate.attachments.attachment_role(role);if(!r)return {false,"Choose an existing role"};
  std::vector<Uuid> created;
  for(const auto& id:editor_.session_.selection.ordered) {
    const auto* board=candidate.owning_artboard(id);
    if(!board||candidate.effective_lock(id,LockScope::hierarchy))continue;
    const auto child=candidate.create_group({board->id,id,candidate.children_of(id)->size()},{});
    if(child.text().empty()||!candidate.rename_node(child,r->name+" attachment")||
        !candidate.attachments.set_attachment_tag({{},child,role,bounds}))return {false,"Cannot create attachment null"};
    created.push_back(child);
  }
  if(created.empty())return {false,"Select attachment parent objects"};
  return editor_.structural_action("Create Attachment Nulls",[&]{editor_.session_.document=std::move(candidate);editor_.session_.selection.ordered=created;editor_.session_.selection.primary=created.front();return true;});
}
ActionResult PhysicsCommands::connect_clones() {
  if(editor_.session_.selection.ordered.size()!=1)return {false,"Select one Cloner"};
  const auto id=editor_.session_.selection.ordered.front();const auto* cloner=editor_.session_.document.find_generate_modifier(id);
  if(!cloner||cloner->kind!=GenerateModifierKind::cloner)return {false,"Select one Cloner"};
  return create_constraint(ConstraintKind::hinge,CreationMode::selection_aware);
}
}
