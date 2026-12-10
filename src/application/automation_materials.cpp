#include "vecto/core/automation_materials.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include <algorithm>
namespace vecto::core {
MaterialDescribeResult AutomationCommands::describe_materials(std::span<const std::string> materials,
    std::span<const std::string> owners) const {
  MaterialDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) {
    result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result;
  }
  if (materials.size() > 512 || owners.size() > 512) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Describe at most 512 Materials or owners"}; return result;
  }
  const auto& document = editor_.session_.document;
  for (const auto& id : materials) if (!document.surface_materials.find(Uuid{id})) {
    result.refusal = LifecycleRefusal{"not_found", "Material does not exist"}; return result;
  }
  for (const auto& id : owners) if (!document.contains_node(Uuid{id})) {
    result.refusal = LifecycleRefusal{"not_found", "Tag owner does not exist"}; return result;
  }
  const auto matches = [](auto ids, const Uuid& id) { return ids.empty() || std::ranges::find(ids, id.text()) != ids.end(); };
  for (const auto& material : document.surface_materials.all().items) if (matches(materials, material.id)) {
    if (result.materials.size() == 512) { result.truncated = true; break; }
    result.materials.push_back(material);
  }
  for (const auto& tag : document.surface_materials.all().tags)
    if (matches(owners, tag.owner) && matches(materials, tag.material)) {
      if (result.tags.size() == 512) { result.truncated = true; break; }
      result.tags.push_back(tag);
    }
  return result;
}
MaterialEditReceipt edit_materials(EditorServices& editor,const AutomationState& expected,const MaterialEditRequest& request) {
  MaterialEditReceipt receipt;
  const auto finish=[&](std::optional<LifecycleRefusal> refusal={}) {
    receipt.refusal=std::move(refusal);receipt.state=editor.automation.state();return receipt;
  };
  if(const auto refusal=editor.automation.lifecycle_precondition(expected))return finish(refusal);
  if(editor.automation.state()!=expected)return finish(LifecycleRefusal{"stale_state","Refresh the document state before editing Materials"});
  if(editor.automation.busy())return finish(LifecycleRefusal{"busy","Finish the current edit before editing Materials"});
  const auto& ids=request.targets;const auto& kind=request.kind;
  if(ids.size()>512 || request.name.size()>1024)return finish(LifecycleRefusal{"limit_exceeded","At most 512 targets and 1024 name bytes are supported"});
  if((kind=="duplicate" || kind=="rename" || kind=="make_unique" || kind=="restore_imported") && ids.size()!=1)
    return finish(LifecycleRefusal{"invalid_request","This command needs exactly one target"});
  if(kind!="create" && kind!="delete_unused" && ids.empty())
    return finish(LifecycleRefusal{"invalid_request","Name at least one target"});
  std::vector<Uuid> unique;
  for(const auto& id:ids) {
    if(!is_uuid_v7(id.text()) || std::ranges::find(unique,id)!=unique.end())
      return finish(LifecycleRefusal{"invalid_request","Targets must be distinct UUIDs"});
    unique.push_back(id);
  }
  const auto history=expected.history;
  ActionResult result{false,"Unknown Material command"};
  if(kind=="create")result=editor.materials.create(request.name,&receipt.created);
  else if(kind=="duplicate")result=editor.materials.duplicate(ids.front(),&receipt.created);
  else if(kind=="rename")result=editor.materials.rename(ids.front(),request.name);
  else if(kind=="delete")result=editor.materials.erase(ids);
  else if(kind=="delete_unused")result=editor.materials.delete_unused();
  else if(kind=="reset_imported")result=editor.materials.reset_imported(ids);
  else if(kind=="assign")result=editor.materials.assign(ids,request.material,request.slot,&receipt.created);
  else if(kind=="remove_tags") {
    for(const auto& id:ids)if(!editor.session.document().surface_materials.find_tag(id))
      return finish(LifecycleRefusal{"not_found","Material tag does not exist"});
    result=editor.constraints.remove_tags(ids);
  }
  else if(kind=="relink")result=editor.materials.relink(ids,request.material);
  else if(kind=="surface")result=editor.materials.set_surface(ids,request.slot);
  else if(kind=="make_unique")result=editor.materials.make_unique(ids.front(),&receipt.created);
  else if(kind=="restore_imported")result=editor.materials.restore_imported(ids.front());
  else if(kind=="select_users")result=editor.materials.select_users(ids);
  else if(kind=="output_size")result=editor.materials.set_output_size(ids,request.output_size);
  else if(kind=="preview_size")result=editor.materials.set_preview_size(ids,request.preview_size);
  if(!result.ok)return finish(LifecycleRefusal{"refused",result.message});
  receipt.history_recorded=editor.automation.state().history!=history;
  return finish();
}

}
